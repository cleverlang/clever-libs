# lib-libp2p hill-climb progress

Branch `perf/c2-lib-libp2p`, baseline `bad5ac5`. Clever 0.4.2, Homebrew clang 23.1.5,
`-O3 -mcpu=native -DNDEBUG`, Apple M5 Max.

**How to read the numbers.** The Mac was shared with 30+ agents (load average 100-350), so the
score is retired user instructions from `/usr/bin/time -l` for one process per row at
`--rounds 3`, setup included. `min_ns` is the best round seen and is noisy: compare it only
loosely. Rust was not rerun in this sprint, so no new Rust ratios are claimed.

## Baseline (`bad5ac5`)

| Row | Instructions (M) | min ns/op |
|---|---:|---:|
| noise_handshake | 2549.5 | 3,257,540 (contended) |
| noise_aead_64 | 890.3 | 456.5 |
| noise_aead_1k | 1118.0 | 7,493.9 (contended) |
| noise_aead_16k | 4389.6 | 70,289 (contended) |
| noise_aead_64k | 3450.6 | 91,611 (contended) |
| yamux_mux_demux_1k | 19.2 | 74.2 |
| yamux_duplex_tcp_1k | 216.5 | 1,654.2 |
| multiaddr_codec | 313.0 | 306.7 |
| peerid_ed25519 | 191.2 | 186.9 |
| kad_routing | 335.7 | insert 97.6 / closest20 2,128 |
| kad_wire_codec | 388.4 | 646.4 |
| gossipsub_rpc_codec | 146.5 | 225.4 |
| gossipsub_engine | 298.0 | publish 545.5 / score 40.3 / heartbeat 796 |

## Wins

### 1. Comb-based X25519 keygen, word-wide key compares, cached closest-K distances

- `noiseInit` uses `tls13.x25519Base` (Edwards comb) in place of the generic Montgomery ladder.
- `kadXorCmp` / `kadKeysEqual` compare 64-bit words. `kadTableClosestK` caches the leading 64
  distance bits and rejects far peers without a full compare.
- noise_handshake 2549.5M -> 2290.4M (-10%), kad_routing 335.7M -> 257.6M (-23%),
  closest20 2,128 -> 705 ns, gossipsub_engine 298.0M -> 202.3M (-32%, via the shared compare).
- Gate: 178/178 unit under ASan+UBSan, Yamux TCP and QUIC UDP live tests, 5/5 + 39/39 laws,
  `clever secrets` with the one expected declassification.
