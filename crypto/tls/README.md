# clever-tls

A sans-I/O TLS 1.3 client and server in pure CleverLang 0.5 (0 C implementation files, 0 `unsafe` in `src/`).

You own the socket, clock, randomness and buffers. The engine owns the
protocol transitions. The C and Wasm distributions in `dist/` and the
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
See the [API and status layout](src/api.clvr).

The group and share masks in the example offer both X25519 and
X25519MLKEM768. The server signs with Ed25519. The client accepts Ed25519
or ECDSA P-256 certificates against one anchor, not a general chain. An
empty server name disables SNI and hostname verification; zero time disables
validity-period checks. Use fresh cryptographic entropy for every connection.

## Architecture and verified invariants

**21 laws proven: 20 bit-vector proofs and 1 Lean proof.** These concern
specific operations, not a proof of the complete handshake or cipher suites.

| Module | Proofs | Invariants |
|---|---:|---|
| [Record layer](src/wire/record.clvr) | 8 BV | Nonce encoding and XOR injectivity, sequence advancement, seal and open bounds, padding scan. |
| [Handshake](src/proto/handshake.clvr) | 8 BV | Role and phase restrictions on messages, Finished and KeyUpdate gating, group masks. |
| [X.509](src/wire/x509.clvr) | 2 BV | DER length minimality and element end offsets. |
| [AEAD](src/crypto/aead.clvr) | 2 BV + 1 Lean | Poly1305 arithmetic identities and a byte shuffle equivalent to lane rotation. |

## Build and verify

Use `clever` with Lean and `cadical` on `PATH`. Ensure the `crypto`
standard library path referenced in [clever.toml](clever.toml) points to
your local `cleverlang` checkout before checking the repository. Run each
proof at its declaring module, not just the API entry point.

```sh
clever check src/api.clvr
for f in src/wire/record.clvr src/wire/x509.clvr src/proto/handshake.clvr src/crypto/aead.clvr; do
  clever prove "$f" --cache out/prove-cache -o "/tmp/tls13-${f##*/}.proofs.json" || exit 1
  clever laws "$f" --vacuity -n 100 --seed 1 || exit 1
done
```

Build the example from the **consumer** directory on Apple silicon:

```sh
clever check main.clvr
clever c main.clvr --exe --platform darwin-arm64 --llvm --cleverlibc -o demo
```

## License

[Apache License 2.0 with LLVM Exceptions](LICENSE) (`Apache-2.0 WITH LLVM-exception`). See also [NOTICE](NOTICE).
