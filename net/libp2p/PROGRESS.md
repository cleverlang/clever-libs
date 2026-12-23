# lib-libp2p hill-climb progress

Branch `perf/c2-lib-libp2p`, baseline `bad5ac5`. Clever 0.4.2, Homebrew clang 23.1.5,
`-O3 -mcpu=native -DNDEBUG`, Apple M5 Max.

**How to read the numbers.** The Mac was shared with 30+ agents (load average 100-350), so the
score is retired user instructions from `/usr/bin/time -l` for one process per row at
`--rounds 3`, setup included. `min_ns` is the best round seen and is noisy: compare it only
loosely. Rust ratios are in the last section.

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
- yamux_duplex_tcp_1k 219.6M -> 205.2M (-6.5%, mean of 3 interleaved runs against the baseline).
- The Noise nonce change does not show in the noise_aead rows: at most 0.4% fewer instructions,
  cycles and time within noise. It is kept because the code is simpler, not as a speed win.

Gate for 2-5, run once on the combined tree at `9ab01d0` (the three commits before it were not
tested separately): 184/184 unit checks under ASan+UBSan, Yamux TCP and QUIC UDP live tests,
5/5 + 39/39 laws, `clever secrets` with the one expected declassification. The strict
`--require-noabort` C/Wasm builds and live Rust interop were first run for wins 6-9.

### 6. Bucket-ordered closest-K, free-slot hint, word-wide CPL

- `kadTableClosestK` walks buckets in XOR order from the target's bucket and stops once K peers are
  found. Insertion starts from a lowest-free-slot hint in former padding.
- kad_routing 257.6M -> 229.7M; closest20 705 -> 217 ns, insert 97.6 (baseline) -> 70 ns.
- New precondition: `entries` must be maintained by the `kadTable*` functions. Entries written into
  the array by hand, without bucket links, used to be found by the full scan and no longer are.
  The model test added in win 1 did exactly that; it now drives the table through its API, so its
  duplicate-key tie case (which the API cannot produce) is gone.

### 7. Combined tag+value writes, reused tag word, varint and message-reset shortcuts

- One- and two-byte varints skip the general encoder and decoder. Encoders write tag and value
  together. Decoders take the length from the word already loaded for the tag.
- kad_wire_codec 294.3M -> 256.7M (439 ns), gossipsub_rpc_codec 118.7M -> 114.5M (184 ns).

### 8. Yamux slot guess, GossipSub scan shortcuts, single-division score multiply

- Stream lookup tries slot (id-1)/2 before scanning. New row yamux_64_streams_1k (Clever only, no
  Rust counterpart): 33.9M -> 22.6M, 47.4 -> 23.5 ns.
- A full mcache window and an all-expired IDONTWANT ring are detected with one read.
  gossipsub_engine at 9 rounds: 259M -> 218M, cycles -15%.
- `scoreMul` uses one division when both magnitudes fit in 32 bits: heartbeat 526-552 -> 502-513 ns,
  row instructions and cycles unchanged.

### 9. Word-wide multiaddr segment scan, in-place decode

- multiaddr_codec 240.0M -> 222.7M, 261 -> 224 ns.

Tried and dropped: a vectorised forward move in `pbFinishForward` (no gain on either codec row).

## Current against baseline (rounds 3, instructions)

| Row | Baseline | Now | Change |
|---|---:|---:|---:|
| noise_handshake | 2550.1M | 2289.1M | -10% (cycles -15%) |
| noise_aead_* | | | no measurable change |
| yamux_mux_demux_1k | 19.1M | 15.0M | -22% (85.9 -> 23.4 ns) |
| yamux_duplex_tcp_1k | 219.6M | 205.2M | -6.5% |
| multiaddr_codec | 313.0M | 222.7M | -29% |
| peerid_ed25519 | 191.2M | 121.8M | -36% |
| kad_routing | 335.7M | 229.7M | -32% (closest20 2,128 -> 217 ns) |
| kad_wire_codec | 388.4M | 256.7M | -34% |
| gossipsub_rpc_codec | 146.5M | 114.5M | -22% |
| gossipsub_engine | 298.0M | 82.7M | -72% |

## Parity with the baseline source

Seeded drivers were compiled against `bad5ac5` and against this tree, and their digests compared.
All were identical: Kademlia and GossipSub codecs (30,000 messages each, with mutated bytes and
short buffers), Base58 and varints (60,000), Yamux session state (60,000 frames), multiaddr
(60,000), and the GossipSub engine (60,000 operations with peer churn, 758,734 actions).
The drivers are not in the repository. Kademlia routing is covered by model tests, not by these.

## Gate for wins 6-9

Run once on the combined tree, not per commit: 191/191 unit checks under ASan+UBSan, Yamux TCP and
QUIC UDP live tests, 5/5 + 39/39 laws, `clever secrets` with the one expected declassification, and
strict `--require-noabort` C and Wasm builds of `src/api.clvr`.

Live interop with rust-libp2p 0.57.1 over TCP (Noise, Yamux, identify, ping, GossipSub, Kademlia),
Clever side under ASan+UBSan: Clever client to Rust server and Rust client to Clever server both
passed, 3 of 3 runs each.

## Against rust-libp2p 0.57.1

Same harness rows, locked release profile (fat LTO, default target CPU). Two passes, one with
Clever first and one with Rust first. ns/op are the best round over both passes. The ratio is the
*lower* of the two passes' best-round ratios. Load average was 55-80, which inflates both sides, so
treat the ratios as approximate; TCP varied most (3.4x to 6.2x).

| Row | Clever ns | Rust ns | Rust / Clever, at least |
|---|---:|---:|---:|
| gossipsub_10k_fanout | 181.3 | 5,050.9 | 27.8x |
| gossipsub_peer_score | 10.0 | 89.6 | 8.3x |
| gossipsub_rpc_codec | 175.8 | 1,120.1 | 6.3x |
| kad_rt_closest20 | 166.0 | 6,563.3 | 31.9x |
| kad_rt_insert_256 | 54.6 | 718.3 | 12.3x |
| kad_wire_codec | 411.8 | 2,797.0 | 6.8x |
| multiaddr_codec | 185.7 | 1,264.6 | 6.6x |
| noise_aead_16k | 20,836.6 | 77,405.6 | 3.5x |
| noise_aead_1k | 2,068.4 | 5,400.2 | 2.6x |
| noise_aead_64 | 449.3 | 599.7 | 1.3x |
| noise_handshake | 332,160.0 | 512,052.1 | 1.5x |
| peerid_ed25519 | 103.7 | 2,318.1 | 22.4x |
| yamux_duplex_tcp_1k | 1,445.3 | 6,578.3 | 3.4x |

BENCHMARKS.md lists the workload differences that apply. In particular the GossipSub publish and
Kademlia routing rows compare fixed caller-owned tables with general-purpose Rust structures.
go-libp2p was not measured. gossipsub_heartbeat and yamux_64_streams_1k have no Rust row here, and
the in-memory yamux_mux_demux_1k row is left out because the two sides do different work.
