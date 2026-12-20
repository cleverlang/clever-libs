# clever-libp2p Benchmarks (M5 Max vs `rust-libp2p 0.57.1`)

Head-to-head comparison between **clever-libp2p** (`bench/bench_libp2p.clvr`, 100% pure CleverLang compiled to C11 via `clever c --exe` and `clang -O3 -mcpu=native -DNDEBUG`) and **rust-libp2p 0.57.1** (`interop/rust-libp2p/`, compiled with `RUSTFLAGS="-C target-cpu=native" cargo build --release`, `lto = "fat"`, `codegen-units = 1`).

Ratios are `rust_median_ns / clever_median_ns` (> `1.02×` = **WIN**, `0.98×`–`1.02×` = **TIE**, < `0.98×` = **LOSS**).

## Environment & Methodology

- **Machine**: Apple M5 Max, 18 CPU cores, 48 GiB RAM, macOS 27.3 (`arm64-apple-darwin27.3.0`)
- **CleverLang toolchain**: `clever` (`main @ ff689a47`) + Apple clang `21.0.0` (`-O3 -mcpu=native -DNDEBUG`)
- **Rust toolchain**: `rustc 1.98.1 (48a229cea 2026-09-01)` + `libp2p 0.57.1` (`libp2p-noise 0.47.0`, `snow 0.10`, `yamux 0.14.1`, `multiaddr 0.19.1`, `libp2p-identity 0.3.1`, `libp2p-kad 0.49.0`, `libp2p-gossipsub 0.50.1`, `prost 0.14.6`)
- **Host load during measurement**: load average `14.15 14.12 12.75` at start → `11.77 13.59 12.59` at end (other background sessions active on the machine; not a quiescent single-job boot).
- **Schedule**: **11 rounds** per row, alternating process order per row (`clever -> rust` on even rows, `rust -> clever` on odd rows), identical payloads and iteration counts. Peak RSS measured via macOS `/usr/bin/time -l` (`maximum resident set size`, in bytes).

### Brutally Honest Methodology Disclosures

1. **Noise XX AEAD (`tls13` NEON vs pure-Rust `snow`)**: `clever-libp2p` runs `tls13.aeadSeal`/`aeadOpen` (NEON-vectorized ChaCha20-Poly1305 in CleverLang), while `rust-libp2p`'s `snow 0.10` default crypto resolver uses pure-Rust `chacha20poly1305`.
2. **Yamux (`yamux_mux_demux_1k`) is NOT apples-to-apples I/O**: `clever-libp2p` is sans-I/O and executes `yamuxSendData`/`yamuxRecvFrame`/`yamuxSendWindowUpdate` over flat caller-owned `Bytes` buffers (`0` syscalls, `0` async tasks). `rust-libp2p`'s `yamux 0.14` is an async stream muxer driven over `tokio::io::duplex(256 KiB)` + spawned Tokio tasks, so its `1,407.7 ns` includes async task polling and `DuplexStream` ring-buffer copies.
3. **`peer_id.clvr` & `multiaddr.clvr` optimizations**: After an initial run where `multiaddr_codec` (`0.42×`) and `peerid_ed25519` (`0.95×`) lost to `rust-libp2p`, `src/peer_id.clvr` was upgraded to radix-`58^5` 4-byte-limb Base58 encode, a 128-byte LUT + radix-`58^5` Base58 decode, and a canonical 38-byte Ed25519 fast path, while `src/multiaddr.clvr` was collapsed to single-pass `multiaddrDecodeBin` / `multiaddrParseText` with fast IPv4 parsing. Both rows flipped to **WIN** (`4.24×` and `13.86×`).
4. **GossipSub 10k fanout (`gossipsub_10k_fanout`)**: `clever-libp2p` runs `gsDefaultMsgId` (SHA-256) + `gsPublish` (seen dedup, `mcache`, 6-peer mesh fanout into fixed `GsOutbox`), whereas `rust-libp2p` runs `Behaviour::publish()` across 6 connected `MemoryTransport` peers (`ValidationMode::Anonymous`, custom SHA-256 `message_id_fn`, `connection_handler_queue_len = 16384`). Note that `clever-libp2p`'s `GsEngine` uses fixed compile-time capacities (`64` peers, `16` topics, `256`-entry seen ring, `160`-entry mcache), whereas `rust-libp2p` allocates dynamically (`87.25 MiB` Peak RSS vs `2.03 MiB`).
5. **GossipSub Peer Scoring (`gossipsub_peer_score`)**: `clever-libp2p` uses deterministic `10^6` fixed-point `I64` arithmetic (`scoreSetAppScore` + `scoreCompute`); `rust-libp2p` uses IEEE-754 `f64`.

## Summary Tally

- **Matched comparisons**: **14** rows → **14 WINS, 0 TIES, 0 LOSSES**
- **Whole-suite (`--row all --rounds 5`)**:
  - `clever-libp2p`: `1.29 s` wall (`0.94 s` user, `0.00 s` sys), **Peak RSS = `2,834,432 B` (`2.70 MiB`)**
  - `rust-libp2p`: `3.47 s` wall (`3.43 s` user, `0.07 s` sys), **Peak RSS = `93,093,888 B` (`88.78 MiB`)** (**32.8× lower Peak RSS**)

## Detailed Results (Median of 11 Alternating Rounds)

| Benchmark Row | Order | Iters / Round | `clever-libp2p` Median | `clever-libp2p` Throughput / RSS | `rust-libp2p 0.57.1` Median | `rust-libp2p` Throughput / RSS | Speedup (`rust / clever`) | Result |
|---|---:|---:|---:|---:|---:|---:|---:|---|
| `noise_handshake` (XX + Ed25519 sig) | clv→rust | 200 | **209,545.0 ns** | 4,772.2 ops/s · 2.00 MiB | 304,578.5 ns | 3,283.2 ops/s · 4.73 MiB | **1.45×** | **WIN** |
| `noise_aead_64` (64 B seal+open) | rust→clv | 50,000 | **237.6 ns** | 256.88 MB/s · 2.05 MiB | 352.8 ns | 173.02 MB/s · 4.28 MiB | **1.48×** | **WIN** |
| `noise_aead_1k` (1 KiB seal+open) | clv→rust | 20,000 | **1,223.7 ns** | 798.04 MB/s · 2.05 MiB | 3,072.7 ns | 317.82 MB/s · 4.28 MiB | **2.51×** | **WIN** |
| `noise_aead_16k` (16 KiB seal+open) | rust→clv | 5,000 | **10,653.0 ns** | 1,466.72 MB/s · 2.08 MiB | 46,604.6 ns | 335.27 MB/s · 4.36 MiB | **4.37×** | **WIN** |
| `noise_aead_64k` (65,519 B seal+open) | clv→rust | 1,000 | **41,008.0 ns** | 1,523.69 MB/s · 2.28 MiB | 186,673.2 ns | 334.72 MB/s · 4.47 MiB | **4.55×** | **WIN** |
| `yamux_mux_demux_1k` (256 × 1 KiB) | rust→clv | 256 | **50.7 ns** | 19,261.58 MB/s · 1.83 MiB | 1,407.7 ns | 693.72 MB/s · 4.94 MiB | **27.77×** *(sans-I/O vs duplex)* | **WIN** |
| `multiaddr_codec` (text↔bin↔text) | clv→rust | 20,000 | **195.1 ns** | 391.05 MB/s · 1.92 MiB | 827.3 ns | 92.22 MB/s · 4.75 MiB | **4.24×** | **WIN** |
| `peerid_ed25519` (pk→b58→pk) | rust→clv | 20,000 | **124.3 ns** | 291.54 MB/s · 1.92 MiB | 1,722.3 ns | 21.04 MB/s · 4.44 MiB | **13.86×** | **WIN** |
| `kad_rt_insert_256` (256 peers) | clv→rust | 256 | **58.5 ns** | 17.09M ops/s · 2.03 MiB | 438.5 ns | 2.28M ops/s · 6.98 MiB | **7.50×** | **WIN** |
| `kad_rt_closest20` (1,000 queries) | clv→rust | 1,000 | **1,048.0 ns** | 954.2k ops/s · 2.03 MiB | 3,753.0 ns | 266.5k ops/s · 6.98 MiB | **3.58×** | **WIN** |
| `kad_wire_codec` (`FIND_NODE` × 20) | rust→clv | 10,000 | **398.2 ns** | 2,672.77 MB/s · 1.95 MiB | 1,741.2 ns | 611.26 MB/s · 4.63 MiB | **4.37×** | **WIN** |
| `gossipsub_rpc_codec` (v1.2 RPC) | clv→rust | 10,000 | **130.3 ns** | 5,555.17 MB/s · 1.94 MiB | 718.6 ns | 1,007.35 MB/s · 4.64 MiB | **5.51×** | **WIN** |
| `gossipsub_10k_fanout` (10k × 256 B) | rust→clv | 10,000 | **155.8 ns** | 1,567.01 MB/s · 2.03 MiB | 2,868.6 ns | 85.11 MB/s · 87.25 MiB | **18.41×** | **WIN** |
| `gossipsub_peer_score` (score eval) | rust→clv | 10,000 | **18.3 ns** | 54.64M ops/s · 2.03 MiB | 49.0 ns | 20.39M ops/s · 87.25 MiB | **2.68×** | **WIN** |
| `gossipsub_heartbeat` *(Clever-only)* | — | 1,000 | **442.0 ns** | 2.26M ticks/s · 2.03 MiB | — | — | — | — |

## Reproducible Commands

```sh
# 1. Build clever-libp2p native benchmark (-O3 -mcpu=native)
clever c bench/bench_libp2p.clvr --exe -o out/bench_libp2p
clang -O3 -mcpu=native -DNDEBUG out/bench_libp2p.c -o out/bench_libp2p_native

# 2. Build rust-libp2p 0.57.1 benchmark
(cd interop/rust-libp2p && RUSTFLAGS="-C target-cpu=native" cargo build --release)

# 3. Run matched rows (e.g. 11 rounds) with macOS Peak RSS
/usr/bin/time -l ./out/bench_libp2p_native --row all --rounds 11
/usr/bin/time -l ./interop/rust-libp2p/target/release/rust-libp2p-interop bench --row all --rounds 11
```
