# `cleverio` — Async I/O & Structured Concurrency for CleverLang

`cleverio` is CleverLang's flagship **Tokio-equivalent** async I/O, synchronization, framing, timer, and structured concurrency library — written in **100% pure CleverLang (0 `unsafe`)** on top of CleverLang's M:N `kqueue`/`epoll` + min-heap timer wheel runtime (`clv_tasks_run`).

## Why `cleverio`?

| Capability | Rust `tokio` | `cleverio` (CleverLang) |
|---|---|---|
| M:N work-stealing `suspend` tasks + `kqueue`/`epoll` reactor + timer wheel | Yes | Yes (`clv_tasks_run`) |
| Structured concurrency (`scope { spawn }`) | Opt-in (`JoinSet` / tasks can leak via `tokio::spawn`) | **Compiler-enforced** (`Task<T>` cannot escape `scope`) |
| Compile-time data-race freedom | `Send`/`Sync` + `Arc<Mutex<T>>` | **Ownership + capability attenuation (`Net.split()`, `Fs.split()`, `Clock.split()`, `actor class`)** |
| Zero-trap codecs, ring buffer, timer wheel, sync cores | Runtime panics / bounds checks | **`@noabort(strict)` — 15/15 exports, 0 `__builtin_trap()`, 0 allocations** |
| Machine-checked formal proofs over shipped code | External tools | **25/25 kernel-proven `proof by bv` laws (LRAT certificates, 0 `sorry`/`axiom`)** |
| Built-in deterministic seeded simulation | External Turmoil / Loom harnesses | **Built-in `clever sim` & `-DCLEVER_SIM --seed S` bit-exact replay** |

## Headline Numbers vs Rust `tokio 1.54.1` (4 Workers, Fat LTO, `-C target-cpu=native`)

Full tables (including all wins, ties, and honest losses) in [`BENCHMARKS.md`](BENCHMARKS.md):

- **Structured task spawn/join (`10k` / `100k`):** **`0.83 ms` / `8.52 ms`** vs Tokio `4.29 ms` / `42.06 ms` (**5.17x / 4.94x faster**)
- **MPSC `8→1` fan-in (`1M` msgs):** **`29.4 ms`** vs Tokio `127.6 ms` (**4.35x faster**; `1→1` on 4T is an honest `0.46x` loss due to single global queue, while 1T `1→1` wins `12.80x` at 105M msgs/s)
- **Actor request-reply RPC (`500k` RPCs):** **`183.2 ms`** vs Tokio `3,477.2 ms` (**18.98x faster** on 4T; **142.99x faster** on 1T)
- **Async timer storm (`10,000` concurrent `sleep` timers, `1–50 ms`):** **`53.9 ms`** vs Tokio `53.6 ms` (**0.99x tie**)
- **Async TCP echo server (`1,000` concurrent conns × `4 KiB`):** **`137,790 rps`** vs Tokio `136,472 rps` (**1.01x tie/win**; `0.86x–0.93x` across 64/256/1,000 × 64B & 4KiB)

## Modules (`src/`)

- **`src/sync.clv`** — `Oneshot` (`oneshotU64`, `oneshotBytes`, `oneshotString`), bounded `Mpsc` (`mpscU64`, `mpscBytes`), `BroadcastU64` (bounded ring fan-out + lag detection), `WatchU64` (versioned latest-value cell), zero-spin token-bucket `Semaphore` + `SemTracker` (kernel-proven `semTryAcquireStep`/`semReleaseStep`), double-buffered reusable `BarrierState` (500/500 simulation seeds verified), and `CancelToken` (lock-free `Atomic<U64>` + hierarchical parent/child propagation + `CancelState` suspend waiter).
- **`src/codec.clv`** — **100% `@noabort(strict)`** zero-copy framed stream codecs & ring buffer: `RingState` power-of-two ring buffer (`ringWriteBytes`, `ringPeekBytes`, `ringReadBytes`), `LengthDelimited` u32-BE framing (`lenDelimDecode`, `lenDelimEncode`), `Lines` CRLF/LF framing (`linesDecode`, `linesEncode`), and `BufCursor` sliding-window compaction.
- **`src/timer.clv`** — **100% `@noabort(strict)`** saturating deadline arithmetic (`deadlineAfter`, `deadlineRemaining`, `msToNsSat`), 4-level × 64-slot hierarchical timer wheel (`wheelLevel`, `wheelSlot`, `wheelBucket`), binary min-heap timer queue (`timerHeapPush`, `timerHeapPop`, `timerHeapPeekDeadline`, `timerHeapValid`), and async wrappers (`sleepMs`, `sleepUntil`, `yieldNow`, `intervalTick`) wired directly to `clv_tasks_run`'s timer wheel.
- **`src/task.clv`** — Structured concurrency helpers over `scope { spawn }` (`joinSetCollectSum`, `joinSetCollectMax`, `joinSetDrain`, `poolFeedRange`, `poolFeedCancellable`, `tryJoinTasks2`, `tryJoinTasks3`, `gracefulShutdown`).
- **`src/net.clv`** — Tokio-parity capability-safe `TcpListener` (`tcpBind`, `tcpBindLoopback`, `tcpBindReusePort`, `accept`, `acceptNonBlock`, `acceptAsync`), `TcpStream` (`tcpConnect`, `tcpConnectAsync`, `read`, `readAsync`, `readExactAsync`, `readWithTimeoutAsync`, `write`, `writeAsync`, `writeAllAsync`, `writeVectored`/`send2`, `writeVectoredAsync`/`send2Async`, `sendFile`, `shutdown`, `setNoDelay`), and `UdpSocket` (`udpBind`, `sendTo`, `recvFrom`).
- **`src/fs.clv`** — Capability-confined file & directory helpers (`fsReadAll`, `fsWriteAll`, `fsCopyFile`, `fsDirSummary`, concurrent `Fs.split()` traversal `fsConcurrentDirPair`, and zero-copy `fsSendFile`).
- **`src/laws.clv`** — **25/25** kernel-proven `proof by bv` laws over the shipped functions.
- **`src/lib.clv`** — **15/15** `@noabort(strict)` C/Wasm ABI exports.

## Examples (`examples/`)

- **`examples/sim_chaos.clv`** — Deterministic simulation demo: `gatewayRacy` has a check-then-act rate-limiter race that `clever sim` catches deterministically on `seed 0` and `-DCLEVER_SIM` replays identically natively; `gatewaySafe` fixes it using `SemTracker` and passes 500/500 seeds; `simPipeline` combines `Barrier`, `Semaphore`, `Watch`, `Mpsc`, `Oneshot`, `CancelToken`, and `LengthDelimited`.
- **`examples/echo_server.clv`** — Tokio-style M:N async TCP echo server (`scope { spawn }` per connection with `acceptAsync`, `Net.split()`, `readAsync`, `writeAllAsync`).
- **`examples/chat_hub.clv`** — Structured async broadcast hub combining `BroadcastU64`, `Lines` framing, and graceful `CancelToken` shutdown.

## Verification

```bash
./tests/run.sh
```

Verifies:
1. `15/15` `@noabort(strict)` exports matching `tests/noabort.expect`, `0` `__builtin_trap()` instructions (`CLEVER_TV=strict`, `0 unsafe`).
2. `25/25` kernel-proven `proof by bv` laws (`0` failed, `0` `sorry`/`axiom`).
3. Unit tests (`unit_core`, `unit_async`, `chat_hub`) across interpreter, native 1T/4T, ASan/UBSan, and `-DCLEVER_SIM`.
4. Deterministic simulation (`clever sim` + native `-DCLEVER_SIM --seed 0` replay).
5. Live filesystem, UDP, TCP, `LengthDelimited`, `SO_REUSEPORT`, `Fs.split()`, `sendFile`, and **1,000 concurrent async TCP connections + 1,000 concurrent async timers** under both native 4T and ASan/UBSan.

See [`docs/DESIGN.md`](docs/DESIGN.md) for architecture & formal proof coverage, and [`BENCHMARKS.md`](BENCHMARKS.md) for full benchmark tables.
