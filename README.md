# cleverio

Async TCP, UDP and file I/O with structured tasks, synchronization, timers and stream framing. The library and examples are pure CleverLang: **0 C sources and 0 `unsafe`**. Native builds use LLVM and `cleverlibc` directly. The package supports **CleverLang 0.4** and targets **0.5** (`feat/05-monorepo-ir` pre-release).

## Write a length-prefixed frame

Create a `demo/` directory next to `cleverio/`. In `demo/clever.toml`:

```toml
[package]
name = "demo"

[deps]
cleverio = { path = "../cleverio" }
```

In `demo/main.clvr`:

```clever
package demo
import cleverio.*

fun main(io: Io): U8 {
  val (out, err, inp, fs, clock, rng, net, args) = io
  val payload = b"hello"
  var frame = Bytes.zeros(64u64)
  val n = cleverio_len_delim_encode(frame, payload, 60u64)
  if (n != payload.len + 4u64) { return 1u8 }
  out.println(frame.sub(4u64, payload.len))
  0u8
}
```

From `demo/` on Apple Silicon macOS:

```sh
clever check main.clvr
clever c main.clvr --exe --llvm --cleverlibc --platform darwin-arm64 -o demo
./demo
```

This writes a big-endian length followed by the payload, then prints `hello`. The encoder returns the number of bytes written or a high-bit [codec status](src/codec.clvr).

## Run a TCP echo server

From this checkout on Apple Silicon macOS:

```sh
clever c examples/echo_server.clvr --exe --llvm --cleverlibc --platform darwin-arm64 --release -o echo_server
./echo_server 0 1
```

The [server](examples/echo_server.clvr) writes `READY` and a loopback port to stderr, accepts one connection and exits when the handler finishes. The listener splits its `Net` capability for the handler; the `scope` waits for spawned tasks. See the [chat hub](examples/chat_hub.clvr) for broadcast and cancellation and [seeded simulation](examples/sim_chaos.clvr) for scheduling examples.

## Modules

- [Network](src/net.clvr) and [files](src/fs.clvr): TCP listeners and streams, vectored writes, UDP, file reads, copies and directory traversal.
- [Tasks](src/task.clvr) and [synchronization](src/sync.clvr): scoped workers, joins, bounded channels, broadcast, semaphores and cancellation.
- [Codecs](src/codec.clvr) and [timers](src/timer.clvr): ring buffers, length and line framing, deadlines, timer-wheel indexing and a heap queue.

## Verification

**25 kernel-proven bit-vector laws** with no failed proofs or vacuous guards. The [laws](src/laws.clvr) cover ring cursors, framing, semaphore permits, cancellation and timer arithmetic. The [core API](src/lib.clvr) has 15 `@noabort(strict)` exports. The proofs cover scalar state transitions, not all concurrent schedules.

From the repository root, with `clever` and `lean` on `PATH`:

```sh
clever check src/lib.clvr
proofs=$(mktemp -d)
clever prove src/laws.clvr -o "$proofs/laws.json"
clever laws src/laws.clvr --vacuity -n 32
```

The [release harness](tests/run.sh) also exercises native and interpreted code, seeded simulations and live I/O. See [design and proof scope](docs/DESIGN.md).

## Recorded performance

The [existing comparison](BENCHMARKS.md) measures **CleverLang 0.4** (`--llvm --cleverlibc`) against **Tokio 1.54.1** on Apple M5 Max. Source data: [one worker](bench/results_1t.json) and [four workers](bench/results_4t.json). These are medians of five paired rounds, not 0.5 results.

| Spawn and join 100,000 tasks | cleverio | Tokio |
|---|---:|---:|
| One worker | 3.670 ms | 33.622 ms |
| Four workers | 28.499 ms | 40.471 ms |

The programs check matching results but use different runtime primitives. These timings describe that workload, not TCP throughput or all async code.

## License

[Apache License 2.0 with LLVM Exceptions](LICENSE) (`Apache-2.0 WITH LLVM-exception`).
