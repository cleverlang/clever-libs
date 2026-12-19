# `cleverio` — async I/O for CleverLang 0.4

`cleverio` provides structured concurrency, synchronization, framing, timers, TCP, UDP and filesystem helpers. The library, examples, native tests and benchmark drivers are pure CleverLang. Native builds use **LLVM and `cleverlibc`** directly: no C sources, headers, generated C, or separate runtime link step. The optional Tokio comparison uses Rust and a Python runner.

## Getting started

Use a CleverLang 0.4 toolchain with `--llvm --cleverlibc`. `tools/clever.sh` uses `CLEVER_BIN` if set, otherwise `clever` on `PATH`, then `../cleverlang/.lake/build/bin/clever`. The release commands target Apple Silicon macOS.

To use the library from a neighboring package, add this to its `clever.toml`:

```toml
[deps]
cleverio = { path = "../cleverio" }
```

Use `import cleverio.*` or import individual names. The root manifest owns `src/`; the compiler supplies the matching standard library.

To build and run the [echo server](examples/echo_server.clvr) from this checkout:

```bash
mkdir -p out
./tools/clever.sh c examples/echo_server.clvr --exe --llvm --cleverlibc \
  --platform darwin-arm64 --release -o out/echo_server
CLEVER_THREADS=4 ./out/echo_server 8080 64
```

The server listens on loopback, prints `READY 8080` to stderr, accepts 64 connections, and exits after the handlers finish. Each handler receives a split `Net` capability and runs inside the listener's task scope.

## Modules

- [Synchronization](src/sync.clvr): oneshot, bounded MPSC, broadcast, watch, semaphore, reusable barrier and cancellation.
- [Tasks](src/task.clvr): join, drain, worker-pool and graceful shutdown helpers over `scope` and `spawn`.
- [Codecs](src/codec.clvr): power-of-two ring buffer, big-endian length-delimited frames, CRLF/LF lines and sliding buffer cursors.
- [Timers](src/timer.clvr): saturating deadlines, hierarchical wheel indexing, min-heap queue, sleep, yield and interval ticks.
- [Networking](src/net.clvr): TCP listeners and streams, asynchronous reads and writes, vectored I/O, `sendFile`, `SO_REUSEPORT` and UDP sockets.
- [Files](src/fs.clvr): read, write, copy, directory summaries, concurrent `Fs.split()` traversal and file-to-stream transfer.

See the [chat hub](examples/chat_hub.clvr) for framed broadcasts and cancellation, and the [simulation example](examples/sim_chaos.clvr) for a check-then-act race and its fix.

## Verification

```bash
./tests/run.sh
```

1. Check all CleverLang sources without warnings. Require the 15 [expected exports](tests/noabort.expect) to carry `@noabort(strict)`, compile with `--require-noabort`, and check the core LLVM IR for traps. Reject C sources or headers outside the Rust build directory.
2. Prove all 25 [bit-vector laws](src/laws.clvr) with the Clever kernel, reject proof escapes, and check guarded laws for vacuity.
3. Run the core, async and hub tests in the interpreter and as release executables with `CLEVER_THREADS=1` and `4`.
4. Simulate `gatewaySafe` over 500 seeds and `simPipeline` over 200. Require `gatewayRacy` to fail and replay the same precondition trap with `clever run --seed`.
5. Run live filesystem, UDP and TCP tests with both worker settings. This includes 1,000 framed TCP connections in batches of 100 alongside 1,000 timers, interval ticks, dual listeners, split directory scans and `sendFile`.

[Design and proof scope](docs/DESIGN.md) · [Measured results and reproduction commands](BENCHMARKS.md)
