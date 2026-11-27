# `cleverio` Architecture & Design

`cleverio` is CleverLang's Tokio-equivalent async I/O and structured concurrency library. It combines Tokio-grade ergonomics and M:N async scalability with four properties unique to CleverLang:

1. **Compile-Time Data-Race Freedom & Structured Concurrency:** Every spawned task lives strictly inside a lexical `scope { ... }`; tasks cannot outlive their scope (`Task<T>` cannot escape), mutable borrows and world capabilities (`Net`, `Fs`, `Clock`, `Rng`) cannot be aliased across sibling tasks, and messages sent over `Channel<T>` or to `actor class`es have uniqueness enforced statically.
2. **Zero-Trap `@noabort(strict)` Core Modules:** Every framing codec, ring buffer, timer wheel / binary min-heap, semaphore permit step, and cancellation transition compiles under `--require-noabort` with **0 `__builtin_trap()` instructions**, **0 heap allocations**, and **0 `unsafe`**.
3. **Kernel-Proven Formal Laws (`proof by bv`):** All 25 core safety invariants in `src/laws.clvr` are bit-blasted and checked by CleverLang's proof kernel with LRAT certificates (0 `sorry`, 0 `axiom`).
4. **Built-In Deterministic Seeded Simulation (`-DCLEVER_SIM`):** Any async program written with `cleverio` runs unmodified under `clever sim --seeds N` and `-DCLEVER_SIM --seed S` to hunt subtle interleaving bugs and replay them bit-for-bit natively without external harnesses.

## Module Architecture

| Module | Role | Safety Tier |
|---|---|---|
| `src/sync.clvr` | `Oneshot`, `Mpsc`, `BroadcastU64`, `WatchU64`, token-bucket `Semaphore` + `SemTracker`, `BarrierState`, `CancelToken` (`Atomic<U64>` + `CancelState`) | State-machine cores `@noabort(strict)` + `proof by bv`; async wrappers 0 `unsafe` |
| `src/codec.clvr` | `RingState` power-of-two ring buffer, `LengthDelimited` (u32-BE), `Lines` (CRLF/LF), `BufCursor` | **100% `@noabort(strict)`**, 0 traps, 0 allocs |
| `src/timer.clvr` | Saturating deadline arithmetic, 4-level × 64-slot hierarchical timer wheel, binary min-heap `TimerHeap`, async `sleepMs`/`interval`/`timeout` | Core **100% `@noabort(strict)`**, 0 traps, 0 allocs |
| `src/task.clvr` | Structured concurrency combinators (`joinSetCollectSum`, `joinSetCollectMax`, `poolFeedRange`, `poolFeedCancellable`, `tryJoinTasks2/3`, `gracefulShutdown`) | 0 `unsafe`, structured `scope` guarantees |
| `src/net.clvr` | Capability-safe `TcpListener`, `TcpStream`, `UdpSocket` over `Net` (with M:N async reactor `acceptAsync`/`connectAsync`/`recvAsync`/`sendAsync`/`send2Async` + `SO_REUSEPORT`) | 0 `unsafe`, capability-safe |
| `src/fs.clvr` | Capability-confined file & directory helpers (`fsReadAll`, `fsWriteAll`, `fsCopyFile`, `fsDirSummary`, concurrent `Fs.split()` traversal + `sendFile`) | 0 `unsafe`, directory-confined `Fs` |
| `src/laws.clvr` | 25 kernel-proven `proof by bv` laws over shipped functions | 25/25 LRAT kernel-checked |
| `src/lib.clvr` | 15 `@noabort(strict)` C/Wasm ABI exports | 0 `__builtin_trap()`, 0 `unsafe` |

## Capability-Safe Handle Design

CleverLang forbids storing world capabilities (`Net`, `Fs`, `Clock`, `Rng`) inside `data` records so the ownership checker can statically guarantee capability confinement and zero data races across concurrent tasks. Accordingly:

- `TcpListener(handle, boundPort)`, `TcpStream(handle)`, and `UdpSocket(handle, boundPort)` are lightweight value handles.
- Operations borrow `&mut Net` (or split per-task `Net` capabilities via `net.split()`).
- Inside `scope { spawn { ... } }`, each spawned connection handler receives its own attenuated `Net` capability split from the parent — guaranteeing compile-time freedom from socket-table races while sharing the underlying lock-free reactor in `clv_tasks_run`.

## Formal Proof Scope

All 25 laws in `src/laws.clvr` prove invariants directly over the shipped functions:

- **RingBuffer (5 laws):** power-of-two slot bounds (`ring_slot_in_bounds`), length/free conservation (`ring_len_free_conservation`), 64-bit wrap-around tail/head monotonicity (`ring_advance_tail_bounded`, `ring_advance_head_bounded`), write-read roundtrip (`ring_write_read_roundtrip`).
- **LengthDelimited & BE32 (4 laws):** exact 32-bit big-endian bijection (`be32_roundtrip_bytes`, `be32_roundtrip_u32`), frame bounds & overflow safety (`len_delim_bounds`), mandatory rejection of oversized frames (`len_delim_rejects_oversize`).
- **Lines Codec (2 laws):** payload/consumed bounds and CRLF stripping (`line_finish_bounds`), packed result bijection (`line_pack_roundtrip`).
- **Semaphore Core (3 laws):** exact permit conservation (`sem_acquire_conservation`), bounded saturation on release (`sem_release_bounded`), acquire-release inverse (`sem_acquire_release_roundtrip`).
- **CancelToken State Machine (4 laws):** firing sets cancelled (`cancel_fire_sets_cancelled`), strict monotonicity (`cancel_monotonic`, `cancel_step_monotonic`), parent-to-child propagation (`cancel_child_propagates`).
- **Timer Wheel, Deadlines & Min-Heap (7 laws):** saturating monotonicity (`deadline_after_monotonic`), order preservation (`deadline_after_order`), exact remaining-time relation (`deadline_remaining_exact`), bucket bounds `< 256` (`wheel_bucket_in_bounds`), level monotonicity (`wheel_level_monotone`), binary heap parent/child inverse and strict descent (`heap_parent_child_inverse`, `heap_parent_strictly_smaller`).

Note on scope: `proof by bv` verifies the pure scalar/bit-vector transition steps for **all** 64-bit inputs; loop-level properties over dynamic buffers and concurrent actor schedules are additionally verified by `@noabort(strict)` static trap elimination, unit tests under ASan/UBSan, and multi-hundred-seed `clever sim` verification.
