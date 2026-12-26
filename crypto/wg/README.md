# clever-wg

The protocol core of WireGuard in [Clever](../cleverlang): the
`Noise_IKpsk2_25519_ChaChaPoly_BLAKE2s` handshake, cookies, transport packets, the anti-replay window
and session rotation, as a sans-I/O engine. One C file with a plain C ABI, or one WebAssembly
module with no imports. The host brings sockets, clock, randomness, timers and routing.

- **Cannot trap.** All 32 exports are `@noabort(strict)`: the compiler checks, on every build, that
  no input, buffer contents or call sequence makes them trap, allocate, recurse or call the
  host. `out/dist/clever_wg.c` has no trap or abort call and no heap call; `out/dist/clever_wg.wasm` has 0
  `unreachable` and 0 imports. No `unsafe`.
- **Secrets are typed.** Keys, chaining keys, transcript hashes, DH results, keystream and expected
  tags are `Secret<..>`, which the compiler keeps out of branches, indexes, divisions and traps. 20
  functions declassify, each listed in `tests/declassify.expect`.
- **83 laws proven**: 82 by Clever's kernel, 1 by Lean's. The replay window is proven sound over an
  arbitrary counter and any sequence of accepts; messages, padding, timestamps, expiry and layout,
  and the algebra of BLAKE2s, ChaCha20, Poly1305 and X25519's reductions.
  [docs/DESIGN.md](docs/DESIGN.md) says what they do not cover.
- **Interoperates.** Live with Cloudflare's BoringTun 0.7.1 in both directions, with and without a
  pre-shared key, with rekeying, reordering and cookies.

Not audited. It is a core, not a VPN: no sockets, no TUN device, no routing table.

## Use

```c
#include "clever_wg.h"                                   /* include/; link what tools/ffi/ship.py builds */

uint64_t st[256]; uint8_t ks[704];                       /* the tunnel: public, secret */
wg_init(st, ks, my_private, peer_public, psk);           /* psk: zeros for none */

/* initiator */
wg_initiate(st, ks, msg, 148, random32, my_index, tai64n, now_ms);
wg_consume_response(st, ks, response, 92, now_ms);       /* then send, if only a keepalive */

/* responder */
wg_consume_initiation(st, ks, msg, 148, now_ms);
wg_respond(st, ks, response, 92, random32, my_index, now_ms);

/* transport */
n = wg_encap(st, ks, packet, sizeof packet, ip, ip_len, mtu, now_ms);
n = wg_decap(st, ks, out, sizeof out, packet, packet_len, now_ms);
wg_tick(st, ks, now_ms);                                 /* about once a second */
```

A result at or above 2^64 - 256 is an error (`src/layout.clvr`). Output buffers must not overlap
inputs. `now_ms` is a monotonic clock in milliseconds. Under load: `wg_cookie_secret`,
`wg_under_load`, `wg_consume_cookie`. Several peers: one tunnel each, `wg_initiation_static` and
`wg_receiver` to choose. The comments in `src/api.clvr` are the reference.

## Numbers

The last recorded run on an Apple M5 Max, one core, 15 alternating rounds, 27 rows, each against two
competitors: **42 wins, 5 ties, 7 losses** (15, 5 and 7 against BoringTun 0.7.1; 27 of 27 won against
wireguard-go's per-packet code). A win is a median ratio of 1.02 or more. The machine was busy
(load 80), so the times are high and rows near 1 are uncertain. The losses are all to BoringTun:
encap of 512 and 1420 bytes, decap of 16384, encap + decap of 64, 512 and 4096, and `mac1-generate`.

| | clever-wg | BoringTun | wireguard-go |
|---|---:|---:|---:|
| full handshake | 265 us | 492 us | 1507 us |
| encap + decap, 64 B | 674 ns | 651 ns | 969 ns |
| encap + decap, 1420 B | 3.17 us | 3.82 us | 8.35 us |
| encap + decap, 16384 B | 28.9 us | 38.1 us | 60.1 us |
| replay check, in order | 2.23 ns | 3.49 ns | 4.53 ns |
| mac1 check | 373 ns | 482 ns | 1939 ns |

On a quiet Zen 5 core, against Blood's `wireguard` benchmark (`bench/blood/`): the handshake is 1.16x
faster, empty packets 1.47x, 16 KiB 1.13x and 64 KiB 1.25x; packets of 64 to 1420 bytes are 3 to
10% slower.

[BENCHMARKS.md](BENCHMARKS.md) has every row, the method, and what it does not show (other
CPUs, several cores, real networks); the raw log is in `bench/results/`.

## Build and test

```sh
tests/run.sh            # the gate (tests/run.sh --full: all of it)
tools/dist.sh           # include/, and C and Wasm in out/dist/, from src/
bench/run.sh            # the benchmark, then BENCHMARKS.md
```

Needs `clever` (`CLEVER_BIN`, or a cleverlang checkout beside this one), clang, node, python3,
wabt, cargo, and Go for the benchmark. Third-party code is fetched into `out/`, never into `$HOME`.

`tests/run.sh --full`: 1,827 vector checks (RFC 7693, 7748, 8439, XChaCha, BLAKE2s KATs, KDF),
1,113,795 engine checks against reference models, 200 rounds of BoringTun interop (89,600 packets
byte for byte), 300,000 adversarial cases under ASan and UBSan (0 crashes, 0 accepted forgeries),
the fuzz cases replayed in both wasm modules, and 22 planted bugs, all caught.
