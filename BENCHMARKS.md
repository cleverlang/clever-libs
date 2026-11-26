# clever-libp2p Benchmarks (M5 Max vs `rust-libp2p 0.57.1`)

Head-to-head comparison between **clever-libp2p** (`bench/bench_libp2p.clv`, 100% pure CleverLang compiled to C11 via `clever c --exe` and `clang -O3 -mcpu=native -DNDEBUG`) and **rust-libp2p 0.57.1** (`interop/rust-libp2p/`, compiled with `RUSTFLAGS="-C target-cpu=native" cargo build --release`, `lto = "fat"`, `codegen-units = 1`).

Ratios are `rust_median_ns / clever_median_ns` (> `1.02x` = **WIN**, `0.98x`–`1.02x` = **TIE**, < `0.98x` = **LOSS**).

## Environment & Methodology

- **Machine**: Apple M5 Max, 18 CPU cores, 48 GiB RAM, macOS 27.3 (`arm64-apple-darwin27.3.0`)
- **CleverLang toolchain**: `clever` (`main @ ff689a47`) + Apple clang `21.0.0` (`-O3 -mcpu=native -DNDEBUG`)
- **Rust toolchain**: `rustc 1.98.1 (48a229cea 2026-09-01)` + `libp2p 0.57.1` (`libp2p-noise 0.47.0`, `snow 0.10`, `yamux 0.14.1`, `multiaddr 0.19.1`, `libp2p-identity 0.3.1`, `libp2p-kad 0.49.0`, `libp2p-gossipsub 0.50.1`, `prost 0.14.6`)
- **Host load during measurement**: load average `11.74 8.19 7.48` at start → `14.71 9.06 7.81` at end (other background sessions active on the machine; not a quiescent single-job boot).
- **Schedule**: **11 rounds** per row, alternating process order per row (`clever -> rust` on even rows, `rust -> clever` on odd rows), identical payloads and iteration counts. Peak RSS measured via macOS `/usr/bin/time -l` (`maximum resident set size`, in bytes).

### Brutally Honest Methodology Disclosures

1. **Noise XX AEAD (`tls13` NEON vs pure-Rust `snow`)**: `clever-libp2p` runs `tls13.aeadSeal`/`aeadOpen` (NEON-vectorized ChaCha20-Poly1305 in CleverLang), while `rust-libp2p`'s `snow 0.10` default crypto resolver uses pure-Rust `chacha20poly1305`.
2. **Yamux (`yamux_mux_demux_1k`) is NOT apples-to-apples I/O**: `clever-libp2p` is sans-I/O and executes `yamuxSendData`/`yamuxRecvFrame`/`yamuxSendWindowUpdate` over flat caller-owned `Bytes` buffers (`0` syscalls, `0` async tasks). `rust-libp2p`'s `yamux 0.14` is an async stream muxer driven over `tokio::io::duplex(256 KiB)` + spawned Tokio tasks, so its `1,517.3 ns` includes async task polling and `DuplexStream` ring-buffer copies.
3. **`multiaddr_codec` and `peerid_ed25519` LOSSES**: `clever-libp2p` loses both rows (`0.42x` and `0.95x`). Our `multiaddrParseText`/`multiaddrFormatText` and `base58Encode`/`base58Decode` do byte-at-a-time loops with fixed stack arrays rather than `rust-libp2p`'s `bs58` + slice-based multiaddr parser.
4. **GossipSub 10k fanout (`gossipsub_10k_fanout`)**: `clever-libp2p` runs `gsDefaultMsgId` (SHA-256) + `gsPublish` (seen dedup, `mcache`, 6-peer mesh fanout into fixed `GsOutbox`), whereas `rust-libp2p` runs `Behaviour::publish()` across 6 connected `MemoryTransport` peers (`ValidationMode::Anonymous`, custom SHA-256 `message_id_fn`, `connection_handler_queue_len = 16384`). Note that `clever-libp2p`'s `GsEngine` uses fixed compile-time capacities (`64` peers, `16` topics, `256`-entry seen ring, `160`-entry mcache), whereas `rust-libp2p` allocates dynamically (`87.28 MiB` Peak RSS vs `1.98 MiB`).
5. **GossipSub Peer Scoring (`gossipsub_peer_score`)**: `clever-libp2p` uses deterministic `10^6` fixed-point `I64` arithmetic (`scoreSetAppScore` + `scoreCompute`); `rust-libp2p` uses IEEE-754 `f64`.

## Summary Tally

- **Matched comparisons**: **14** rows → **12 WINS**, **0 TIES**, **2 LOSSES**
- **Whole-suite (`--row all --rounds 5`)**:
  - `clever-libp2p`: `2.15 s` wall (`1.49 s` user, `0.00 s` sys), **Peak RSS = `2,834,432 B` (`2.70 MiB`)**
  - `rust-libp2p`: `4.45 s` wall (`3.90 s` user, `0.03 s` sys), **Peak RSS = `122,355,712 B` (`116.69 MiB`)** (**43.2× lower Peak RSS**)

## Detailed Results (Median of 11 Alternating Rounds)

| Benchmark Row | Order | Iters / Round | `clever-libp2p` Median | `clever-libp2p` Throughput / RSS | `rust-libp2p 0.57.1` Median | `rust-libp2p` Throughput / RSS | Speedup (`rust / clever`) | Result |
|---|---:|---:|---:|---:|---:|---:|---:|---|
| `noise_handshake` (XX + Ed25519 sig) | clv→rust | 200 | **226,815.0 ns** | 4,408.8 ops/s · 2.00 MiB | 343,088.5 ns | 2,914.7 ops/s · 4.72 MiB | **1.51×** | **WIN** |
| `noise_aead_64` (64 B seal+open) | rust→clv | 50,000 | **259.7 ns** | 235.02 MB/s · 2.05 MiB | 380.7 ns | 160.34 MB/s · 4.28 MiB | **1.47×** | **WIN** |
| `noise_aead_1k` (1 KiB seal+open) | clv→rust | 20,000 | **1,337.8 ns** | 729.97 MB/s · 2.05 MiB | 3,366.4 ns | 290.09 MB/s · 4.28 MiB | **2.52×** | **WIN** |
| `noise_aead_16k` (16 KiB seal+open) | rust→clv | 5,000 | **11,009.4 ns** | 1,419.24 MB/s · 2.08 MiB | 48,493.8 ns | 322.21 MB/s · 4.36 MiB | **4.40×** | **WIN** |
| `noise_aead_64k` (65,519 B seal+open) | clv→rust | 1,000 | **42,943.0 ns** | 1,455.04 MB/s · 2.28 MiB | 187,612.5 ns | 333.05 MB/s · 4.47 MiB | **4.37×** | **WIN** |
| `yamux_mux_demux_1k` (256 × 1 KiB) | rust→clv | 256 | **50.7 ns** | 19,261.58 MB/s · 1.81 MiB | 1,517.3 ns | 643.64 MB/s · 4.97 MiB | **29.93×** *(sans-I/O vs duplex)* | **WIN** |
| `multiaddr_codec` (text↔bin↔text) | clv→rust | 20,000 | 1,863.6 ns | 40.93 MB/s · 1.89 MiB | **785.0 ns** | 97.19 MB/s · 4.75 MiB | **0.42×** | **LOSS** |
| `peerid_ed25519` (pk→b58→pk) | rust→clv | 20,000 | 1,816.3 ns | 19.95 MB/s · 1.89 MiB | **1,717.1 ns** | 21.10 MB/s · 4.42 MiB | **0.95×** | **LOSS** |
| `kad_rt_insert_256` (256 peers) | clv→rust | 256 | **54.6 ns** | 18.32M ops/s · 2.00 MiB | 472.0 ns | 2.12M ops/s · 6.95 MiB | **8.64×** | **WIN** |
| `kad_rt_closest20` (1,000 queries) | clv→rust | 1,000 | **1,054.0 ns** | 948.8k ops/s · 2.00 MiB | 3,785.6 ns | 264.2k ops/s · 6.95 MiB | **3.59×** | **WIN** |
| `kad_wire_codec` (`FIND_NODE` × 20) | rust→clv | 10,000 | **398.5 ns** | 2,670.76 MB/s · 1.89 MiB | 1,720.0 ns | 618.79 MB/s · 4.70 MiB | **4.32×** | **WIN** |
| `gossipsub_rpc_codec` (v1.2 RPC) | clv→rust | 10,000 | **133.7 ns** | 5,413.90 MB/s · 1.92 MiB | 646.6 ns | 1,119.44 MB/s · 4.61 MiB | **4.84×** | **WIN** |
| `gossipsub_10k_fanout` (10k × 256 B) | rust→clv | 10,000 | **158.2 ns** | 1,543.24 MB/s · 1.98 MiB | 2,850.3 ns | 85.65 MB/s · 87.28 MiB | **18.02×** | **WIN** |
| `gossipsub_peer_score` (score eval) | rust→clv | 10,000 | **18.3 ns** | 54.64M ops/s · 1.98 MiB | 49.9 ns | 20.06M ops/s · 87.28 MiB | **2.73×** | **WIN** |
| `gossipsub_heartbeat` *(Clever-only)* | — | 1,000 | **443.0 ns** | 2.26M ticks/s · 1.98 MiB | — | — | — | — |

## Reproducible Commands

```sh
# 1. Build clever-libp2p native benchmark (-O3 -mcpu=native)
clever c bench/bench_libp2p.clv --exe -o out/bench_libp2p
clang -O3 -mcpu=native -DNDEBUG out/bench_libp2p.c -o out/bench_libp2p_native

# 2. Build rust-libp2p 0.57.1 benchmark
(cd interop/rust-libp2p && RUSTFLAGS="-C target-cpu=native" cargo build --release)

# 3. Run matched rows (e.g. 11 rounds) with macOS Peak RSS
/usr/bin/time -l ./out/bench_libp2p_native --row all --rounds 11
/usr/bin/time -l ./interop/rust-libp2p/target/release/rust-libp2p-interop bench --row all --rounds 11
```
