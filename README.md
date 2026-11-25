# clever-quic

The protocol core of QUIC v1 (RFC 9000, 9001, 9002) and HTTP/3 (RFC 9114, with RFC 9204's QPACK) in
[Clever](../cleverlang): packets, keys, frames, loss recovery, congestion control, HTTP/3 frames and
header compression, sans I/O. One C file with a plain C ABI, or one WebAssembly module with no imports.

- **Cannot trap.** All 38 exports are `@noabort(strict)`: the compiler checks, on every build, that no
  input makes them trap, allocate, recurse or call the host. `dist/clever_quic.c` has no trap or abort
  call and no heap call; `dist/clever_quic.wasm` has 0 `unreachable` and 0 imports. No `unsafe`.
- **136 laws proven** by Clever's kernel: varints are a bijection, packet numbers reconstruct through
  every wraparound, header protection undoes itself, nonces never repeat, ACK ranges never underflow,
  QPACK integers round-trip, and more. [docs/DESIGN.md](docs/DESIGN.md) says what they do not cover.
- **Secrets are typed.** Keys, keystreams and tags are `Secret<..>`, kept out of branches and indexes
  by the compiler. Functions that declassify are listed in `tests/declassify.expect`.
- **Byte-exact.** RFC 9001 Appendix A, every value, read from the RFC's text; OpenSSL on random packets.
- **Interoperates** with Cloudflare quiche 0.30.1: packets, frames, QPACK and recovery compared layer by
  layer, live connections opened and rebuilt byte for byte, our packets read by its server.

Not audited, and not a connection: no TLS handshake, streams, flow control or sockets. AES-128-GCM and
ChaCha20-Poly1305 only. QPACK uses the static table only. DESIGN.md lists what is left to the host.

## Use

```c
#include "clever_quic.h"                                        /* dist/ */

uint64_t tx[416], rx[416], h[12], res[4];                       /* key contexts: secret */
uint8_t cs[32], ss[32];
quic_initial_secrets(cs, ss, dcid, dcid_len);                   /* a client's first packet */
quic_keys_install(rx, 1, cs);                                   /* 1 AES-128-GCM, 2 ChaCha20 */

quic_header_parse(pkt, n, my_cid_len, h);                       /* h[0] type, h[8] packet number, h[10] end */
uint64_t len = quic_unprotect(rx, 1, out, cap, pkt, h[10], h[8], largest, res);
uint64_t k = quic_frames_decode(out, len, h[0], records, 8 * 64, ranges, 256, stop);

uint64_t hl = quic_short_header(hdr, 64, cid, cid_len, 0, 0, pn, quic_pn_len(pn, acked));
len = quic_protect(tx, alg, pkt, cap, hdr, hl, pn, frames, frames_len);

quic_rec_sent(st, words, 2, pn, len, 3, now);                   /* 2: application data; 3: ack-eliciting, in flight */
quic_rec_ack(st, words, 2, ranges, nr, 0, n, delay, 0, now, acked, cap, lost, cap, res);

quic_h3_headers(out, cap, 0, text, text_len, fields, 4 * n, n); /* HEADERS with its field section */
quic_qpack_decode(section, len, out, cap, fields, nf, 1, used);
```

A result at or above 2^64 - 256 is an error (`src/layout.clv`). Outputs must not overlap inputs. The
comments at each function in `src/` are the reference.

## Numbers

One recorded run on an Apple M5 Max, one core, 15 alternating rounds, 27 rows: **35 wins, 1 tie, 16
losses** (17/1/9 against quiche, 18/0/7 against ngtcp2 and nghttp3). **AES-128-GCM loses by 5 to 11
times**: Clever has no AES instruction, so it is constant-time software here, and so is every Initial
packet.

| | clever-quic | quiche | ngtcp2 / nghttp3 |
|---|---:|---:|---:|
| Initial: decrypt + frames, 1200 B | 1.55 us | **0.50 us** | **0.36 us** |
| 1-RTT ChaCha20-Poly1305 protect + unprotect, 1200 B | **1.43 us** | 1.53 us | 1.77 us |
| 1-RTT AES-128-GCM protect + unprotect, 1200 B | 3.07 us | **0.33 us** | **0.41 us** |
| parse STREAM + ACK (16 ranges) + CRYPTO | **26 ns** | 419 ns | 67 ns |
| decode 1000 varints | 1.27 us | **1.04 us** | 1.89 us |
| decode a browser's HEADERS | **0.68 us** | 1.51 us | 1.27 us |
| recovery: 16 sent, one ACK, one loss | **109 ns** | 731 ns | n/a |

The layers do not all do equal work (quiche copies and allocates where this leaves data in place; its
recovery keeps more). [BENCHMARKS.md](BENCHMARKS.md) has every row, the method and the caveats; the raw
log is in `bench/results/`.

## Build and test

```sh
tests/run.sh            # the gate (tests/run.sh --full: all of it)
tools/dist.sh           # dist/ from src/
bench/run.sh            # the benchmark, then BENCHMARKS.md
```

Needs `clever` (`CLEVER_BIN`, or a cleverlang checkout beside this one), clang, node, python3, wabt, cargo,
cmake and OpenSSL 3. References and crates are fetched into `out/`, pinned by hash, never into `$HOME`.
