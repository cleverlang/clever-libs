# clever-libp2p Benchmarks (M5 Max vs `rust-libp2p 0.57.1`)

Historical comparisons used **clever-libp2p** (`bench/bench_libp2p.clvr`, 100% pure CleverLang compiled to C11 via `clever c --exe` and `clang -O3 -mcpu=native -DNDEBUG`) and **rust-libp2p 0.57.1** (`interop/rust-libp2p/`, compiled with `RUSTFLAGS="-C target-cpu=native" cargo build --release`, `lto = "fat"`, `codegen-units = 1`).

Ratios are `rust_median_ns / clever_median_ns` (> `1.02×` = **WIN**, `0.98×`–`1.02×` = **TIE**, < `0.98×` = **LOSS**).

## Current workload checks

At `db9db9c` both runners completed `--row all --rounds 11`, Clever first, then Rust. The run used Clever 0.3.0 `b132e0f9`, Apple clang 21.0.0 with `-O3 -mcpu=native -DNDEBUG` and rustc 1.100.1 with the locked release profile and default target CPU. These are local medians in ns per operation. The earlier tables below retain their original measurements.

| Row | Clever | Rust |
|---|---:|---:|
| Noise XX handshake | 210775.0 | 290355.2 |
| Yamux duplex TCP per KiB | 978.0 | 3317.1 |
| Kademlia insert | 58.5 | 388.7 |
| Kademlia closest 20 | 1102.0 | 3847.7 |
| Kademlia wire codec | 410.7 | 1772.3 |
| GossipSub publish/enqueue | 328.7 | 3624.2 |

Both runners derive fixtures from SHA-256 of `bench-peer-seed:` and a little-endian 64-bit index. Noise uses fixed test-only keys prepared before timing. Both precompute Kademlia targets and use port 4001 for all 20 FIND_NODE peers. Rust routing includes address management. Clever uses a fixed table.

The `gossipsub_10k_fanout` selector measures publish/enqueue with six mesh peers, flood publishing disabled, SHA-256 over topic and payload, and duplicate lookup. Clever emits six outbox actions per publish. Rust queues work through `Behaviour::publish`. Cache capacities and queue implementations differ. Application delivery is checked separately by TCP interop and has no throughput measurement here.

Both CLIs accept 1–64 rounds, reject unknown rows, and accept emitted row names such as `kad_wire_codec` as selectors for their workload group. `mib_sec` uses 1,048,576 bytes per MiB. The historical throughput values below use the same binary divisor.

## Historical full-duplex Yamux TCP loopback

Each round uses a fresh IPv4 loopback TCP connection with TCP_NODELAY and a single thread driving both peers. Each peer opens two streams. Every stream carries 512 blocks of 1,024 bytes **in each direction**. A block includes the stream ID, sequence number and a direction-specific fill byte. Both receivers check every byte and EOF. One operation is one delivered KiB, giving 4,096 operations (4 MiB) per round.

Timing starts with stream opening and ends when both sides have completed their reads and writes, including FIN. TCP setup, mux construction and connection teardown are outside the timer. Clever uses the nonblocking [loopback driver](loopback/duplex.clvr) and Rust uses Tokio’s current-thread runtime with `yamux` 0.14.1. Both have a ten-second timeout. Only the separate Clever stress test deliberately stalls a stream and injects Ping and RST.

| Workload | Implementation | Rounds | Median ns/KiB | Min–max ns/KiB | MiB/s |
|---|---|---:|---:|---:|---:|
| `yamux_duplex_tcp_1k` | Clever | 11 | 1,435.7 | 1,159.6–2,172.1 | 680.19 |
| `yamux_duplex_tcp_1k` | Rust | 11 | 3,964.1 | 3,731.9–8,767.0 | 246.35 |

This run used Clever 0.3.0 (monorepo build), Apple clang 21.0.0 and rustc 1.100.1 with the release flags below. The Clever process ran first, followed by Rust. These measurements are separate from the historical suite below. The older `yamux_mux_demux_1k` row compares a Clever sans-I/O codec with Tokio’s in-memory duplex stream and has no TCP traffic.

## Historical M5 Max environment and methodology

- **Machine**: Apple M5 Max, 18 CPU cores, 48 GiB RAM, macOS 27.3 (`arm64-apple-darwin27.3.0`)
- **CleverLang toolchain**: `clever` (`main @ ff689a47`) + Apple clang `21.0.0` (`-O3 -mcpu=native -DNDEBUG`)
- **Rust toolchain**: `rustc 1.98.1 (48a229cea 2026-09-01)` + `libp2p 0.57.1` (`libp2p-noise 0.47.0`, `snow 0.10`, `yamux 0.14.1`, `multiaddr 0.19.1`, `libp2p-identity 0.3.1`, `libp2p-kad 0.49.0`, `libp2p-gossipsub 0.50.1`, `prost 0.14.6`)
- **Host load during measurement**: load average `14.15 14.12 12.75` at start → `11.77 13.59 12.59` at end (other background sessions active on the machine; not a quiescent single-job boot).
- **Schedule**: **11 rounds** per row, alternating process order per row (`clever -> rust` on even rows, `rust -> clever` on odd rows), with the fixture and timing differences below. Peak RSS measured via macOS `/usr/bin/time -l` (`maximum resident set size`, in bytes).

### Methodology disclosures

1. **Noise XX AEAD (`tls13` NEON vs pure-Rust `snow`)**: `clever-libp2p` runs `tls13.aeadSeal`/`aeadOpen` (NEON-vectorized ChaCha20-Poly1305 in CleverLang), while `rust-libp2p`'s `snow 0.10` default crypto resolver uses pure-Rust `chacha20poly1305`.
2. **Yamux (`yamux_mux_demux_1k`) is NOT apples-to-apples I/O**: `clever-libp2p` is sans-I/O and executes `yamuxSendData`/`yamuxRecvFrame`/`yamuxSendWindowUpdate` over flat caller-owned `Bytes` buffers (`0` syscalls, `0` async tasks). `rust-libp2p`'s `yamux 0.14` is an async stream muxer driven over `tokio::io::duplex(256 KiB)` + spawned Tokio tasks, so its `1,407.7 ns` includes async task polling and `DuplexStream` ring-buffer copies.
3. **`peer_id.clvr` & `multiaddr.clvr` optimizations**: After an initial run where `multiaddr_codec` (`0.42×`) and `peerid_ed25519` (`0.95×`) lost to `rust-libp2p`, `src/peer_id.clvr` was upgraded to radix-`58^5` 4-byte-limb Base58 encode, a 128-byte LUT + radix-`58^5` Base58 decode, and a canonical 38-byte Ed25519 fast path, while `src/multiaddr.clvr` was collapsed to single-pass `multiaddrDecodeBin` / `multiaddrParseText` with fast IPv4 parsing. Both rows flipped to **WIN** (`4.24×` and `13.86×`).
4. **Historical GossipSub publishing** used topic plus payload on Clever and payload alone on Rust. Clever used flood publishing and inserted seen IDs without lookup. Rust could begin with four mesh peers. The historical 18.41× ratio describes those publish/enqueue loops only. Neither loop waited for subscriber delivery.
5. **GossipSub Peer Scoring (`gossipsub_peer_score`)**: `clever-libp2p` uses deterministic `10^6` fixed-point `I64` arithmetic (`scoreSetAppScore` + `scoreCompute`); `rust-libp2p` uses IEEE-754 `f64`.

6. **Historical input differences** included different identity seed prefixes (`bench-peer-seed:` and `bench-peer-key:`), ports 4001 versus 4001–4020 in FIND_NODE, and Rust timing static key generation and target-key construction. Compare these rows only within their original conditions.

## Historical summary

- The original 14 paired rows included the unmatched Yamux microbenchmark. The historical whole-suite figures predate the TCP row.
- **Whole-suite (`--row all --rounds 5`)**:
  - `clever-libp2p`: `1.29 s` wall (`0.94 s` user, `0.00 s` sys), **Peak RSS = `2,834,432 B` (`2.70 MiB`)**
  - `rust-libp2p`: `3.47 s` wall (`3.43 s` user, `0.07 s` sys), **Peak RSS = `93,093,888 B` (`88.78 MiB`)** (**32.8× lower Peak RSS**)

## Historical Detailed Results (Median of 11 Alternating Rounds)

| Benchmark Row | Order | Iters / Round | `clever-libp2p` Median | `clever-libp2p` Throughput / RSS | `rust-libp2p 0.57.1` Median | `rust-libp2p` Throughput / RSS | Speedup (`rust / clever`) | Result |
|---|---:|---:|---:|---:|---:|---:|---:|---|
| `noise_handshake` (XX + Ed25519 sig) | clv→rust | 200 | **209,545.0 ns** | 4,772.2 ops/s · 2.00 MiB | 304,578.5 ns | 3,283.2 ops/s · 4.73 MiB | **1.45×** | **WIN** |
| `noise_aead_64` (64 B seal+open) | rust→clv | 50,000 | **237.6 ns** | 256.88 MiB/s · 2.05 MiB | 352.8 ns | 173.02 MiB/s · 4.28 MiB | **1.48×** | **WIN** |
| `noise_aead_1k` (1 KiB seal+open) | clv→rust | 20,000 | **1,223.7 ns** | 798.04 MiB/s · 2.05 MiB | 3,072.7 ns | 317.82 MiB/s · 4.28 MiB | **2.51×** | **WIN** |
| `noise_aead_16k` (16 KiB seal+open) | rust→clv | 5,000 | **10,653.0 ns** | 1,466.72 MiB/s · 2.08 MiB | 46,604.6 ns | 335.27 MiB/s · 4.36 MiB | **4.37×** | **WIN** |
| `noise_aead_64k` (65,519 B seal+open) | clv→rust | 1,000 | **41,008.0 ns** | 1,523.69 MiB/s · 2.28 MiB | 186,673.2 ns | 334.72 MiB/s · 4.47 MiB | **4.55×** | **WIN** |
| `yamux_mux_demux_1k` (256 × 1 KiB) | rust→clv | 256 | **50.7 ns** | 19,261.58 MiB/s · 1.83 MiB | 1,407.7 ns | 693.72 MiB/s · 4.94 MiB | *(sans-I/O vs in-memory duplex)* | Unmatched |
| `multiaddr_codec` (text↔bin↔text) | clv→rust | 20,000 | **195.1 ns** | 391.05 MiB/s · 1.92 MiB | 827.3 ns | 92.22 MiB/s · 4.75 MiB | **4.24×** | **WIN** |
| `peerid_ed25519` (pk→b58→pk) | rust→clv | 20,000 | **124.3 ns** | 291.54 MiB/s · 1.92 MiB | 1,722.3 ns | 21.04 MiB/s · 4.44 MiB | **13.86×** | **WIN** |
| `kad_rt_insert_256` (256 peers) | clv→rust | 256 | **58.5 ns** | 17.09M ops/s · 2.03 MiB | 438.5 ns | 2.28M ops/s · 6.98 MiB | **7.50×** | **WIN** |
| `kad_rt_closest20` (1,000 queries) | clv→rust | 1,000 | **1,048.0 ns** | 954.2k ops/s · 2.03 MiB | 3,753.0 ns | 266.5k ops/s · 6.98 MiB | **3.58×** | **WIN** |
| `kad_wire_codec` (`FIND_NODE` × 20) | rust→clv | 10,000 | **398.2 ns** | 2,672.77 MiB/s · 1.95 MiB | 1,741.2 ns | 611.26 MiB/s · 4.63 MiB | **4.37×** | **WIN** |
| `gossipsub_rpc_codec` (v1.2 RPC) | clv→rust | 10,000 | **130.3 ns** | 5,555.17 MiB/s · 1.94 MiB | 718.6 ns | 1,007.35 MiB/s · 4.64 MiB | **5.51×** | **WIN** |
| `gossipsub_10k_fanout` (10k × 256 B) | rust→clv | 10,000 | **155.8 ns** | 1,567.01 MiB/s · 2.03 MiB | 2,868.6 ns | 85.11 MiB/s · 87.25 MiB | 18.41× | Unmatched |
| `gossipsub_peer_score` (score eval) | rust→clv | 10,000 | **18.3 ns** | 54.64M ops/s · 2.03 MiB | 49.0 ns | 20.39M ops/s · 87.25 MiB | **2.68×** | **WIN** |
| `gossipsub_heartbeat` *(Clever-only)* | — | 1,000 | **442.0 ns** | 2.26M ticks/s · 2.03 MiB | — | — | — | — |

## Reproducible Commands

```sh
# 1. Build clever-libp2p native benchmark (-O3 -mcpu=native)
mkdir -p out
clever c bench/bench_libp2p.clvr --exe --keep-c -o out/bench_libp2p
clang -O3 -mcpu=native -DNDEBUG out/bench_libp2p.c -o out/bench_libp2p_native

# 2. Build rust-libp2p 0.57.1 benchmark
(cd interop/rust-libp2p && cargo build --release --locked)

# 3. Matched TCP workload, then the historical in-memory workload
./out/bench_libp2p_native --row yamux_duplex_tcp_1k --rounds 11
./interop/rust-libp2p/target/release/rust-libp2p-interop bench --row yamux_duplex_tcp_1k --rounds 11
./out/bench_libp2p_native --row yamux_mux_demux_1k --rounds 11
./interop/rust-libp2p/target/release/rust-libp2p-interop bench --row yamux_mux_demux_1k --rounds 11

# 4. Current full suite (includes TCP and requires permission to bind)
/usr/bin/time -l ./out/bench_libp2p_native --row all --rounds 11
/usr/bin/time -l ./interop/rust-libp2p/target/release/rust-libp2p-interop bench --row all --rounds 11
```
