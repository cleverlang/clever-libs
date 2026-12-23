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

### 2. Indexed GossipSub seen ring, live-peer iteration (`db36ce2`)

- Message IDs are chained by first byte through spare fields of the seen ring, so a lookup no
  longer scans 256 entries. Struct layout is unchanged.
- Publish, forward, IDONTWANT and heartbeat walk the set bits of peer masks. Score multiplies
  return early on zero.
- gossipsub_engine 202.3M -> 94.9M; publish 204 ns, score 13.8 ns, heartbeat 520 ns.

### 3. Short-field paths in the protobuf codecs (`734dc83`)

- Fields with a one-byte tag and length take two fixed-width moves to write and one load to read.
  All other input, errors included, uses the general code.
- kad_wire_codec 388.4M -> 294.3M (520 ns), gossipsub_rpc_codec 146.5M -> 118.7M (193 ns).

### 4. Table-driven Base58 for 38-byte peer IDs (`a5e6d83`)

- One table product and one carry pass for the Ed25519 peer ID size (38 bytes, 52 characters).
  Column sums peak at 0.677 * 2^64 (encode) and 0.481 * 2^64 (decode).
- peerid_ed25519 191.2M -> 122.0M (135 ns), multiaddr_codec 313.0M -> 246.4M.

### 5. In-place Yamux and Noise state (`9ab01d0`)

- `yamuxRecvFrame` no longer copies the stream tables, and commits only after every check passes.
  Noise transport updates its nonce in place.
- yamux_mux_demux_1k 19.2M -> 14.9M, 74.2 -> 27.3 ns.
- Not measured: the noise_aead rows and yamux_duplex_tcp_1k have not been rerun since this change.

Gate for 2-5, run once on the combined tree at `9ab01d0` (the three commits before it were not
tested separately): 184/184 unit checks under ASan+UBSan, Yamux TCP and QUIC UDP live tests,
5/5 + 39/39 laws, `clever secrets` with the one expected declassification. The strict
`--require-noabort` C/Wasm builds and live Rust interop were not run.
