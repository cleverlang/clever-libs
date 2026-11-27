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

- **Structured task spawn/join (`10k` / `100k`):** **`1.56 ms` / `14.24 ms`** vs Tokio `4.54 ms` / `45.09 ms` (**2.91x / 3.17x faster** on 4T; **6.52x / 7.22x faster** on 1T)
- **MPSC `1→1` & `8→1` (`1M` msgs, cap 256):** **`14.11 ms` / `50.45 ms`** vs Tokio `35.42 ms` / `124.89 ms` (**2.51x / 2.48x faster** on 4T; **9.80x / 9.50x faster** on 1T)
- **Actor request-reply RPC (`500k` RPCs):** **`33.10 ms`** vs Tokio `3,596.97 ms` (**108.67x faster** on 4T; **81.69x faster** on 1T)
- **Async timer storm (`10,000` concurrent `sleep` timers, `1–50 ms`):** **`52.27 ms`** vs Tokio `53.44 ms` (**1.02x faster**)
- **Async TCP echo server (`64 / 256 / 1,000` concurrent conns × `64 B / 4 KiB`):** **`155.9k–176.8k rps`** (**1.01x–1.02x win** on 256c & 1,000c × 4 KiB, **0.99x tie** on 1,000c × 64 B, **0.95x–0.98x** within 2–5% on 64c & 256c × 64 B)

## Modules (`src/`)

- **`src/sync.clvr`** — `Oneshot` (`oneshotU64`, `oneshotBytes`, `oneshotString`), bounded `Mpsc` (`mpscU64`, `mpscBytes`), `BroadcastU64` (bounded ring fan-out + lag detection), `WatchU64` (versioned latest-value cell), zero-spin token-bucket `Semaphore` + `SemTracker` (kernel-proven `semTryAcquireStep`/`semReleaseStep`), double-buffered reusable `BarrierState` (500/500 simulation seeds verified), and `CancelToken` (lock-free `Atomic<U64>` + hierarchical parent/child propagation + `CancelState` suspend waiter).
- **`src/codec.clvr`** — **100% `@noabort(strict)`** zero-copy framed stream codecs & ring buffer: `RingState` power-of-two ring buffer (`ringWriteBytes`, `ringPeekBytes`, `ringReadBytes`), `LengthDelimited` u32-BE framing (`lenDelimDecode`, `lenDelimEncode`), `Lines` CRLF/LF framing (`linesDecode`, `linesEncode`), and `BufCursor` sliding-window compaction.
- **`src/timer.clvr`** — **100% `@noabort(strict)`** saturating deadline arithmetic (`deadlineAfter`, `deadlineRemaining`, `msToNsSat`), 4-level × 64-slot hierarchical timer wheel (`wheelLevel`, `wheelSlot`, `wheelBucket`), binary min-heap timer queue (`timerHeapPush`, `timerHeapPop`, `timerHeapPeekDeadline`, `timerHeapValid`), and async wrappers (`sleepMs`, `sleepUntil`, `yieldNow`, `intervalTick`) wired directly to `clv_tasks_run`'s timer wheel.
- **`src/task.clvr`** — Structured concurrency helpers over `scope { spawn }` (`joinSetCollectSum`, `joinSetCollectMax`, `joinSetDrain`, `poolFeedRange`, `poolFeedCancellable`, `tryJoinTasks2`, `tryJoinTasks3`, `gracefulShutdown`).
- **`src/net.clvr`** — Tokio-parity capability-safe `TcpListener` (`tcpBind`, `tcpBindLoopback`, `tcpBindReusePort`, `accept`, `acceptNonBlock`, `acceptAsync`), `TcpStream` (`tcpConnect`, `tcpConnectAsync`, `read`, `readAsync`, `readExactAsync`, `readWithTimeoutAsync`, `write`, `writeAsync`, `writeAllAsync`, `writeVectored`/`send2`, `writeVectoredAsync`/`send2Async`, `sendFile`, `shutdown`, `setNoDelay`), and `UdpSocket` (`udpBind`, `sendTo`, `recvFrom`).
- **`src/fs.clvr`** — Capability-confined file & directory helpers (`fsReadAll`, `fsWriteAll`, `fsCopyFile`, `fsDirSummary`, concurrent `Fs.split()` traversal `fsConcurrentDirPair`, and zero-copy `fsSendFile`).
- **`src/laws.clvr`** — **25/25** kernel-proven `proof by bv` laws over the shipped functions.
- **`src/lib.clvr`** — **15/15** `@noabort(strict)` C/Wasm ABI exports.

## Examples (`examples/`)

- **`examples/sim_chaos.clvr`** — Deterministic simulation demo: `gatewayRacy` has a check-then-act rate-limiter race that `clever sim` catches deterministically on `seed 0` and `-DCLEVER_SIM` replays identically natively; `gatewaySafe` fixes it using `SemTracker` and passes 500/500 seeds; `simPipeline` combines `Barrier`, `Semaphore`, `Watch`, `Mpsc`, `Oneshot`, `CancelToken`, and `LengthDelimited`.
- **`examples/echo_server.clvr`** — Tokio-style M:N async TCP echo server (`scope { spawn }` per connection with `acceptAsync`, `Net.split()`, `readAsync`, `writeAllAsync`).
- **`examples/chat_hub.clvr`** — Structured async broadcast hub combining `BroadcastU64`, `Lines` framing, and graceful `CancelToken` shutdown.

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
