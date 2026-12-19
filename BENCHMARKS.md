# CleverLang 0.4 `cleverio` vs Rust Tokio 1.54.1

These are **short release checks** on an Apple M5 Max running macOS 27.4, not a full-scale performance study. The [one-worker](bench/results_1t.json) and [four-worker](bench/results_4t.json) reports come from the same `--quick` workload set. Each table gives medians of three alternating paired rounds. The benchmark programs, including argument parsing and timing, use CleverLang with `--exe --llvm --cleverlibc --platform darwin-arm64 --release`. No C driver or separate runtime build is needed.

## Reproduce

Use CleverLang 0.4, Python 3 and Cargo. Set `CLEVER_BIN` to override the compiler found by `tools/clever.sh`. The runner builds `out/clever_bench`, `out/clever_timers`, `out/clever_tcp_echo` and the locked Rust reference binaries before measurement. The recorded runs used rustc 1.100.1, `--release`, fat LTO, one codegen unit, `panic = "abort"` and native CPU tuning.

```bash
export RUSTFLAGS='-C target-cpu=native'
for t in 4 1; do
  python3 bench/run_bench.py --quick --workers "$t" --rounds 3 \
    --include-timers --include-net --out "out/results_${t}t.json"
done
```

For the larger workload set, omit `--quick`. That includes up to 100,000 tasks, one million channel messages, 500,000 RPCs and 1,000 simultaneous TCP connections. Use a sufficiently high file descriptor limit (e.g. `ulimit -n 8192`). Without the optional flags the runner measures tasks, channels and RPCs only. TCP runs are capped at five paired rounds per scenario.

## Tasks, channels, actors and timers

Elapsed times in milliseconds, **lower is better**. A warmup pair is excluded. The runner verifies `NAME N CHECKSUM SECS` and checks the checksum across both runtimes on every warmup and timed sample. `SECS` has six fractional digits. The standalone sync driver accepts `out/clever_bench NAME N [REPS]` and reports the fastest repetition; the paired runner uses one repetition per process.

| Workload | cleverio 1T | Tokio 1T | cleverio 4T | Tokio 4T | Matched checksum |
|---|---:|---:|---:|---:|---:|
| Spawn/join 1,000 | 0.355 | 0.379 | 1.013 | 0.747 | `17826824453337401395` |
| Spawn/join 10,000 | 1.959 | 3.385 | 6.618 | 4.416 | `16301199244788499525` |
| MPSC 1→1, 100,000 | 49.701 | 12.117 | 90.867 | 7.709 | `5000050000` |
| MPSC 8→1, 100,000 | 132.008 | 12.010 | 133.134 | 12.488 | `5000050000` |
| Actor RPC, 5,000 | 2.659 | 25.617 | 24.446 | 35.342 | `396833656` |
| Timer storm, 10,000 | 197.029 | 53.832 | 326.764 | 53.109 | `255000` |

Both channel tests use capacity 256. Actor tests wait for each reply before the next request. Timer tasks sleep for `1 + (i * 17) % 50` milliseconds and sum the requested delays. The implementations use each runtime's own primitives: for example, CleverLang tasks accumulate into an atomic while the Rust spawn test drains a `JoinSet`. Matching checksums establish matching results, not identical internal operations.

## Loopback TCP echo

The same [four-worker load generator](bench/tokio-ref/src/tcp_load.rs) establishes 64 connections, synchronizes on a barrier and sends 50 request/reply pairs per connection. Both servers use `TCP_NODELAY` and a 4 KiB buffer per connection. The client verifies every echoed byte and the runner checks each server's `ECHOED` total (204,800 or 13,107,200 bytes). Throughput is requests/second; latency is p50/p99 in microseconds.

| Workers | Payload | cleverio req/s | Tokio req/s | cleverio p50/p99 | Tokio p50/p99 |
|---:|---:|---:|---:|---:|---:|
| 1 | 64 B | 186,507 | 194,493 | 339.3 / 409.8 | 314.6 / 461.1 |
| 1 | 4 KiB | 178,024 | 187,444 | 352.3 / 486.8 | 336.4 / 432.7 |
| 4 | 64 B | 169,770 | 187,629 | 362.5 / 493.2 | 333.3 / 427.6 |
| 4 | 4 KiB | 171,926 | 184,966 | 361.0 / 492.9 | 341.9 / 463.5 |

On this run, cleverio had lower actor RPC times with both worker counts and lower spawn times with one worker. Tokio had lower channel and timer times and higher TCP throughput in every measured case.
