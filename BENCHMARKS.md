# `cleverio` vs Rust `tokio` Benchmarks

Head-to-head alternating-round (`A-B-B-A`) benchmarks comparing `cleverio` (CleverLang) against **Rust `tokio 1.54.1`** (`rt-multi-thread`, `--release`, `opt-level = 3`, `lto = "fat"`, `codegen-units = 1`, `panic = "abort"`, `-C target-cpu=native`), with identical `-O3 -mcpu=native` C compilation for CleverLang and **bit-identical checksum / payload verification** on every workload.

> **Honesty Policy:** Every win, tie, and loss is reported verbatim from `bench/run_bench.py`.

## Phase 1 Baseline — Concurrency, Channels & Actors (4 Workers, 5 Alternating Rounds)

Machine: Apple Silicon macOS, `CLEVER_THREADS=4` vs `TOKIO_WORKERS=4`.

| Workload | `cleverio` median | Rust `tokio 1.54.1` median | Speedup (`tokio / cleverio`) | Checksum Match |
|---|---:|---:|---:|:---:|
| `task_spawn_10k` (10k structured tasks) | **1.020 ms** | 4.000 ms | **3.92x faster** | `16301199244788499525` |
| `task_spawn_100k` (100k structured tasks) | **8.306 ms** | 41.164 ms | **4.96x faster** | `14974789998629366899` |
| `mpsc_8to1_1M` (1M msgs, 8→1 fan-in, cap 256) | **29.451 ms** | 129.710 ms | **4.40x faster** | `500000500000` |
| `actor_rpc_500k` (500k request-reply RPCs) | **292.378 ms** | 3,570.128 ms | **12.21x faster** | `3964840816096` |
| `mpsc_1to1_1M` (1M msgs, 1→1, cap 256) | 139.090 ms | **30.146 ms** | **0.22x (loss)** | `500000500000` |

### Analysis of Phase 1 Numbers
- **Wins (`task_spawn`, `mpsc_8to1`, `actor_rpc`):** CleverLang compiles `suspend` tasks to compact flat C state machines without heap-allocating per-RPC `oneshot` futures or dynamic `Arc` refcount wrappers, yielding **3.9x–5.0x faster structured task spawn/join**, **4.4x faster 8→1 MPSC fan-in**, and **12.2x faster synchronous actor RPCs** than `tokio`'s actor task + `oneshot::channel` pattern.
- **Honest Loss (`mpsc_1to1_1M`):** With 4 worker threads running only 2 tasks (1 producer + 1 consumer), CleverLang's current single-lock `clv_tasks_run` ready queue incurs cross-thread lock ping-pong and idle-thread wake overhead on uncontended 1→1 handoffs, whereas `tokio::sync::mpsc` uses lock-free per-block atomic pointers with thread-local LIFO slot scheduling.

## Phase 2 — Async TCP Echo Server & 10,000-Timer Storm

*(Pending `@lang-runtime` `feat/async-io-complete` reactor integration; will be populated by `bench/run_bench.py --include-net --include-timers` across 64 / 256 / 1,000 concurrent connections × 64 B & 4 KiB payloads and 10,000 concurrent `sleep` timers!)*
