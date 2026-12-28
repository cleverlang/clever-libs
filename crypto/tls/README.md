# clever-tls

A sans-I/O TLS 1.3 client and server in pure CleverLang 0.5 (0 C implementation files, 0 `unsafe` in `src/`).

You own the socket, clock, randomness and buffers. The engine owns the
protocol transitions. The C header in `include/`, the C and Wasm that `tools/dist.sh` builds and the
interop harnesses are separate from the Clever implementation.

## Generate a ClientHello

In a consumer with this repository as the `tls13` path dependency, save
this as `main.clvr`. Put a trusted DER issuer or pinned certificate at
`issuer.der` in the working directory. The program writes the initial flight
as binary data; it does not connect to or authenticate a peer.

```clever
import tls13.*

fun main(io: Io): U8 {
  val (out, err, inp, fs, clock, rng, net, args) = io
  val path = b"issuer.der"
  val size = fs.size(path)
  if (size == 0u64 || size > CERT_MAX) { return 1u8 }
  val h = fs.open(path, 0u64)
  if (h == 0u64) { return 1u8 }
  var anchor = Bytes.zeros(size)
  val got = fs.readAt(h, 0u64, anchor)
  fs.close(h)
  if (got != size) { return 1u8 }
  var st = Bytes.zeros(tls13_state_size())
  var wk = Bytes.zeros(tls13_work_size())
  var ks: Array<Secret<U8>, 3072> = [0; 3072]
  var entropy = Bytes.zeros(tls13_entropy_size())
  rng.fill(entropy)
  val now = clock.wallNow() / 1000000000u64
  val rc = tls13_client_new(st, wk, ks, entropy, b"example.org", anchor, 3u64, 3u64, now)
  if (rc != 0u64) { return 1u8 }
  val n = tls13_pending(st, wk)
  if (n >= TLS13_ERR || n == 0u64) { return 1u8 }
  var hello = Bytes.zeros(n)
  if (tls13_output(st, wk, hello) != n) { return 1u8 }
  out.write(hello)
  0u8
}
```

For a connection, keep the state, work area and secret key array alive.
Drain `tls13_output` to the socket, pass incoming bytes to `tls13_feed` and
retain the unconsumed suffix. Use `tls13_status` to distinguish pending data,
handshake completion, failure and closure. Exchange application data with
`tls13_read` and `tls13_write`. Counts at or above `TLS13_ERR` are errors.
`tls13_seal` writes records straight into your own buffer of `tls13_sealed_size(n)` bytes,
without the engine's output buffer; send them after everything `tls13_output` gave.
See the [API and status layout](src/api.clvr).

The group and share masks in the example offer both X25519 and
X25519MLKEM768. The bits are 1 X25519, 2 X25519MLKEM768 and 4 secp256r1, the
last for peers that offer only P-256: with groups 7 and shares 3 a client
reaches those servers at the cost of one HelloRetryRequest. A server takes
secp256r1 only when the client sent no share for another accepted group, and
asks for it only when the client names no other accepted group.

The server signs with Ed25519. The client accepts Ed25519
or ECDSA P-256 certificates against one anchor, not a general chain. An
empty server name disables SNI and hostname verification; zero time disables
validity-period checks. Use fresh cryptographic entropy for every connection.

## Opt-in authentication and resumption

The ordinary constructors keep the original sizes (123,392 bytes of state,
37,888 of work and 3,072 of secret storage). Both suites use SHA-256.
AES-128-GCM caches separate read and write schedules in space previously
used by the hybrid exchange. Each key installation refreshes its direction.
Pass writable key storage to `tls13_write`, `tls13_server_ticket` and
`tls13_close`. Half-close retires the closed direction and ticket material.
Fatal alerts and completed closure wipe the
key array. Wipe it yourself on abandonment, and erase caller-owned seeds,
entropy, PSKs and cached sessions when retiring them. Treat configuration
errors as fatal to setup and check every result before sending any bytes.

Receiving a fatal alert discards all pending output. A local failure discards
queued data and attempts to seal a single fatal alert. The engine never
rewinds record numbers. If it discards sealed records, the peer may be
unable to authenticate the alert. Stop application I/O whenever status
bit 3 is set.

### Record limits

The engine caps AES-GCM at 2^24 records per directional key, counting every
record at full cost ([RFC 8446 §5.5](https://www.rfc-editor.org/rfc/rfc8446#section-5.5)).
ChaCha20-Poly1305 stops at 2^64 − 2 records. Rotate keys proactively with
`tls13_key_update`. A write may return a partial count at the limit. Writes
and ticket issuance return `TLS13_ERR_LIMIT` (`TLS13_ERR + 4`) with one
record left. Drain pending output, update the key and retry the unsent
suffix, or close. A fully exhausted key fails the connection. The same
ceilings apply on receive. Zero on a nonempty write indicates backpressure.

### Session tickets

This is [RFC 8446 PSK-DHE](https://www.rfc-editor.org/rfc/rfc8446#section-4.2.11)
with one opaque identity and a trusted caller-side cache. There is no 0-RTT
or PSK-only mode. Keep the cache private, integrity protected and scoped to
one service and authentication policy. Never accept cache records or PSKs
from the network. The ClientHello carries the opaque ID, obfuscated age and binder.
Use a reliable millisecond clock for `now_ms` on each side. Certificate
time `now` remains in Unix seconds. Use
`tls13_feed_at(st, wk, ks, input, now_ms)` for each input on ticket-enabled
connections. The clock must be nondecreasing. The final fragment dates
each usable ticket and samples the age again for a retry. An expired
identity is omitted from ClientHello2. Plain `tls13_feed` reuses the last
clock sample, initially the constructor or cache import time.

The server discards at most 65,536 wire bytes of rejected early data,
including headers. During HelloRetryRequest this ends at the first
handshake fragment of ClientHello2.

1. Allocate `tls13_session_size()` bytes (576) and a separate
   `Array<Secret<U8>, 32>` for each endpoint's cache entry. Call
   `tls13_client_session_new` with the ordinary client arguments followed
   by an empty session slice, a zeroed PSK array and `now_ms`. This advertises
   `psk_dhe_ke`. Start the server normally.
2. After both Finished messages, call `tls13_server_ticket` with the three
   connection buffers, a fresh random ID (use 32 bytes), an independent
   random 32-bit `age_add`, lifetime in seconds (1–604800), `now_ms` and the
   two cache outputs. Store the returned prefix and PSK together under the
   ID. Drain the encrypted NewSessionTicket. Issuance requires the peer's
   DHE mode and is limited to one per connection, with nonce 0.
3. Continue feeding post-handshake records. Call `tls13_client_ticket` with
   the three buffers and the two cache outputs before closing. Zero means
   none saved. Otherwise retain exactly the returned prefix and PSK. The
   latest usable ticket wins. IDs above 512 bytes are ignored only when
   the complete NewSessionTicket fits the 32,768-byte handshake message
   limit (including its header). Larger messages fail with `illegal_parameter`.
4. On a fresh connection, pass the saved client prefix and PSK to
   `tls13_client_session_new`. Immediately after `tls13_server_new`, call
   `tls13_server_session` with the server's cached prefix, PSK and current
   `now_ms` before feeding bytes. Preload one candidate per connection.
   The server considers only the first identity. A cache miss or expiry
   gives a full handshake. An invalid binder for a selected identity
   produces `decrypt_error`. Check status bit 57 after handshake completion
   for actual resumption.

Cache entries bind the client name and trust anchor or the server's name
extension and certificate. Discard tickets when authorization or trust
changes, on certificate expiry, and after use. Resumption authenticates
through the PSK and does not revalidate a certificate.

### Mutual TLS

Use ordinary constructors. Allocate extra state equal to the DER length
on each configured side and keep passing that full buffer. Before any I/O,
call `tls13_server_require_client(st, wk, anchor, now)` with a pinned client
certificate or its direct issuer. Call
`tls13_client_identity(st, wk, ks, cert, seed)` with the client's DER leaf
and 32-byte Ed25519 seed. The seed must match the certificate.

The server requests Ed25519 and ECDSA P-256 with SHA-256, checks the client
purpose when extended key usage is present, and verifies CertificateVerify
before accepting Finished. The Clever client signs with Ed25519 only.
The client checks the issuer signature against `signature_algorithms_cert`
or, when absent, `signature_algorithms`. With no matching identity it
sends an empty Certificate. A server requiring authentication rejects
this with `certificate_required`. Use a dedicated
client issuer or pin for the intended authorization boundary. Any valid
client of that issuer can authenticate. Post-handshake authentication and
resuming a connection configured for mutual TLS are unsupported.

## Architecture and verified invariants

**26 laws proven, including 25 bit-vector proofs and 1 Lean proof.** These concern
specific operations, not a proof of the complete handshake or cipher suites.

| Module | Proofs | Invariants |
|---|---:|---|
| [Record layer](src/wire/record.clvr) | 9 BV | Disjoint schedule slots, nonce encoding and XOR injectivity, sequence advancement, seal and open bounds, padding scan. |
| [Handshake](src/proto/handshake.clvr) | 12 BV | Role and phase restrictions, client authentication, binder and extension bounds, Finished and KeyUpdate gating, group masks. |
| [X.509](src/wire/x509.clvr) | 2 BV | DER length minimality and element end offsets. |
| [AEAD](src/crypto/aead.clvr) | 2 BV + 1 Lean | Poly1305 arithmetic identities and a byte shuffle equivalent to lane rotation. |

## Build and verify

Set `CLEVER_BIN` to the compiler or put `clever` on PATH. The package pins
its vendored crypto dependency. Use the pinned Lean toolchain with CaDiCaL.
The full gate also uses clang, Node, Python 3, wabt, OpenSSL 4.1.0 and the
locked rustls 0.23.46 dependencies in Cargo's offline cache.

```sh
tools/clever.sh check src/api.clvr
tools/clever.sh secrets src/api.clvr
tools/clever.sh lock tests/unit
tools/dist.sh
tests/run.sh --full
```

The gate proves each declaring module, checks vacuity, compares the
declassification list and strict export obligations, runs vector and
sanitizer tests, and replays native cases in both Wasm builds. It uses
OpenSSL memory BIOs and rustls pipes. Set `TLS_TCP=1` for the additional
socket tests. See [benchmarks](BENCHMARKS.md) for timings and reproduction.

Build the example from the **consumer** directory on Apple silicon:

```sh
clever check main.clvr
clever c main.clvr --exe --platform darwin-arm64 --llvm --cleverlibc -o demo
```

## License

[Apache License 2.0 with LLVM Exceptions](LICENSE) (`Apache-2.0 WITH LLVM-exception`). See also [NOTICE](NOTICE).
