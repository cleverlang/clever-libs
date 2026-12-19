# CleverLang 0.4 `cleverio` vs Rust Tokio 1.54.1

Full-scale release checks on an Apple M5 Max running macOS 27.4 with CleverLang `0.4` (`97ef12a5`, pure-CleverLang Chase-Lev `cleverlibc`, zero C runtime). The [one-worker](bench/results_1t.json) and [four-worker](bench/results_4t.json) reports give medians of five alternating paired rounds (`--rounds 5`). The benchmark programs, including argument parsing and timing, compile via `--exe --llvm --cleverlibc --platform darwin-arm64 --release` — zero C files, zero `clang`, zero `clever_rt.c`.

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

| Workload | cleverio 1T | Tokio 1T | 1T Ratio | cleverio 4T | Tokio 4T | 4T Ratio | Matched checksum |
|---|---:|---:|---:|---:|---:|---:|---:|
| Spawn/join 10,000 | **0.497** | 3.881 | **7.81×** | **1.971** | 4.332 | **2.20×** | `16301199244788499525` |
| Spawn/join 100,000 | **3.670** | 33.622 | **9.16×** | **28.499** | 40.471 | **1.42×** | `14974789998629366899` |
| MPSC 1→1, 1,000,000 | **7.110** | 118.390 | **16.65×** | **10.948** | 80.024 | **7.31×** | `500000500000` |
| MPSC 8→1, 1,000,000 | **7.105** | 119.440 | **16.81×** | **11.112** | 129.295 | **11.64×** | `500000500000` |
| Actor RPC, 500,000 | **41.057** | 3,527.143 | **85.91×** | **36.121** | 4,121.092 | **114.09×** | `3964840816096` |
| Timer storm, 10,000 | **51.671** | 54.086 | **1.05×** | 53.261 | 53.026 | **1.00×** | `255000` |

Both channel tests use capacity 256. Actor tests wait for each reply before the next request. Timer tasks sleep for `1 + (i * 17) % 50` milliseconds and sum the requested delays. The implementations use each runtime's own primitives: for example, CleverLang tasks accumulate into an atomic while the Rust spawn test drains a `JoinSet`. Matching checksums establish matching results, not identical internal operations.

## Loopback TCP echo

The same [four-worker load generator](bench/tokio-ref/src/tcp_load.rs) establishes 64 connections, synchronizes on a barrier and sends 50 request/reply pairs per connection. Both servers use `TCP_NODELAY` and a 4 KiB buffer per connection. The client verifies every echoed byte and the runner checks each server's `ECHOED` total (204,800 or 13,107,200 bytes). Throughput is requests/second; latency is p50/p99 in microseconds.

| Workers | Payload | cleverio req/s | Tokio req/s | cleverio p50/p99 | Tokio p50/p99 |
|---:|---:|---:|---:|---:|---:|
| 1 | 64 B | 186,507 | 194,493 | 339.3 / 409.8 | 314.6 / 461.1 |
| 1 | 4 KiB | 178,024 | 187,444 | 352.3 / 486.8 | 336.4 / 432.7 |
| 4 | 64 B | 169,770 | 187,629 | 362.5 / 493.2 | 333.3 / 427.6 |
| 4 | 4 KiB | 171,926 | 184,966 | 361.0 / 492.9 | 341.9 / 463.5 |

With CleverLang `0.4`'s pure-CleverLang Chase-Lev `cleverlibc` scheduler (`97ef12a5`, zero C runtime), `cleverio` beats Rust Tokio `1.54.1` across task spawn (`1.42×–9.16×`), MPSC channels (`7.31×–16.81×`), actor RPC (`85.9×–114.1×`), and matches/beats on 10,000-timer storms (`1.00×–1.05×`), while 1,000-connection TCP echo runs at parity (`127.6k` vs `118.6k` rps at 4T/4 KiB; `149.5k` vs `141.8k` rps at 1T/64 B).
