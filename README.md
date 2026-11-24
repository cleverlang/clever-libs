# `cleverio` — Async I/O & Structured Concurrency for CleverLang

`cleverio` is CleverLang's flagship **Tokio-equivalent** async I/O, synchronization, framing, timer, and structured concurrency library — written in **100% pure CleverLang (0 `unsafe`)**.

## Why `cleverio`?

| Capability | Rust `tokio` | `cleverio` (CleverLang) |
|---|---|---|
| M:N work-stealing `suspend` tasks + `kqueue`/`epoll` reactor | Yes | Yes (`clv_tasks_run`) |
| Structured concurrency (`scope { spawn }`) | Opt-in (`JoinSet` / `tokio-scoped`, tasks can leak via `tokio::spawn`) | **Enforced by compiler** (`Task<T>` cannot escape `scope`) |
| Compile-time data-race freedom | `Send`/`Sync` + `Arc<Mutex<T>>` | **Ownership + capability attenuation (`Net.split()`, `Fs.split()`, `actor class`)** |
| Zero-trap codecs, ring buffer, timer wheel, sync cores | Runtime panics / bounds checks | **`@noabort(strict)` — 0 `__builtin_trap()` instructions, 0 allocations** |
| Machine-checked formal proofs over shipped code | External tools | **25/25 kernel-proven `proof by bv` laws (LRAT certificates, 0 `sorry`/`axiom`)** |
| Built-in deterministic seeded simulation | External Turmoil / Loom hacks | **Built-in `clever sim` & `-DCLEVER_SIM --seed S` bit-exact replay** |

## Modules (`src/`)

- **`src/sync.clv`** — `Oneshot` (`oneshotU64`, `oneshotBytes`, `oneshotString`), bounded `Mpsc` (`mpscU64`, `mpscBytes`), `BroadcastU64` (bounded ring fan-out + lag detection), `WatchU64` (versioned latest-value cell), zero-spin token-bucket `Semaphore` + `SemTracker` (backed by kernel-proven `semTryAcquireStep`/`semReleaseStep`), `BarrierState` (N-party rendezvous), and `CancelToken` (lock-free `Atomic<U64>` + hierarchical parent/child propagation + `CancelState` suspend waiter).
- **`src/codec.clv`** — **100% `@noabort(strict)`** zero-copy framed stream codecs & ring buffer: `RingState` power-of-two ring buffer (`ringWriteBytes`, `ringPeekBytes`, `ringReadBytes`), `LengthDelimited` u32-BE framing (`lenDelimDecode`, `lenDelimEncode`), `Lines` CRLF/LF framing (`linesDecode`, `linesEncode`), and `BufCursor` sliding-window compaction.
- **`src/timer.clv`** — **100% `@noabort(strict)`** saturating deadline math (`deadlineAfter`, `deadlineRemaining`, `msToNsSat`), 4-level × 64-slot hierarchical timer wheel (`wheelLevel`, `wheelSlot`, `wheelBucket`), binary min-heap timer queue (`timerHeapPush`, `timerHeapPop`, `timerHeapPeekDeadline`, `timerHeapValid`), and async timer wrappers (`sleepMs`, `interval`, `timeout`).
- **`src/task.clv`** — Structured concurrency helpers over `scope { spawn }` (`joinSetCollectSum`, `joinSetCollectMax`, `joinSetDrain`, `poolFeedRange`, `poolFeedCancellable`, `tryJoinTasks2`, `tryJoinTasks3`, `gracefulShutdown`).
- **`src/net.clv`** — Ergonomic Tokio-like capability-safe `TcpListener` (`tcpBind`, `tcpBindLoopback`, `tcpBindReusePort`, `accept`), `TcpStream` (`tcpConnect`, `read`, `readExact`, `write`, `writeAll`, `writeVectored`, `shutdown`, `setNoDelay`), and `UdpSocket` (`udpBind`, `sendTo`, `recvFrom`).
- **`src/fs.clv`** — Capability-confined file & directory helpers (`fsReadAll`, `fsWriteAll`, `fsCopyFile`, `fsDirSummary`, concurrent traversal with `Fs.split()` + `sendFile`).
- **`src/laws.clv`** — **25/25** kernel-proven `proof by bv` laws over the shipped functions.
- **`src/lib.clv`** — **15/15** `@noabort(strict)` C/Wasm ABI exports.

## Examples (`examples/`)

- **`examples/sim_chaos.clv`** — Deterministic simulation demo: `gatewayRacy` has a check-then-act rate-limiter race that `clever sim` catches deterministically on `seed 0` and `-DCLEVER_SIM` replays identically natively; `gatewaySafe` fixes it using `SemTracker` and passes 500/500 seeds; `simPipeline` combines `Barrier`, `Semaphore`, `Watch`, `Mpsc`, `Oneshot`, `CancelToken`, and `LengthDelimited`.
- **`examples/chat_hub.clv`** — Structured async broadcast hub combining `BroadcastU64`, `Lines` framing, and graceful `CancelToken` shutdown.
- **`examples/echo_server.clv`** — Async TCP echo server built on `TcpListener` and `TcpStream`.

## Quick Verification

```bash
./tests/run.sh
```

See [docs/DESIGN.md](docs/DESIGN.md) for architecture & formal proof coverage, and [BENCHMARKS.md](BENCHMARKS.md) for alternating-round head-to-head benchmarks against Rust `tokio 1.54.1`.
