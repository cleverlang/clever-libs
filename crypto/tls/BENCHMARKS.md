# TLS 1.3 benchmarks

These measurements predate the TLS audit fixes. The native logs in
`bench/results/` identify the measured C source by digest.

On an Apple M5 Max, the cached AES-128-GCM implementation completed a full
X25519 handshake in **110.1 µs** and a hybrid handshake in **135.9 µs**.
Both beat OpenSSL 4.1.0 and trailed rustls 0.23.46. On AES records Clever
led both peers at 64 B and 1 KiB. At 16 KiB it beat rustls and trailed
OpenSSL. Both peers moved more data on the 1 MiB stream.

| Suite | Against OpenSSL (wins / ties / losses) | Against rustls (wins / ties / losses) |
|---|---:|---:|
| TLS_AES_128_GCM_SHA256 | 4 / 0 / 2 | 3 / 0 / 3 |
| TLS_CHACHA20_POLY1305_SHA256 | 5 / 0 / 1 | 2 / 1 / 3 |
| Both suites | 9 / 0 / 3 | 5 / 1 / 6 |

Each ratio is the median of **peer time divided by Clever time** across
15 paired rounds. Above 1.05 is a win, below 0.95 a loss, and the interval
between them is a tie. The margin is a reporting convention.
The ratio can differ from the quotient of the displayed medians.

## Native results

### AES-128-GCM handshakes (both sides in microseconds, lower is better)

| group | Clever | OpenSSL 4.1.0 | OpenSSL / Clever | rustls 0.23.46 | rustls / Clever | Clever's client / server |
|---|---:|---:|---|---:|---|---|
| X25519 + Ed25519 | 110.1 | 235.8 | **2.132** (win) | 102.3 | **0.927** (loss) | 70.4 / 37.9 |
| X25519MLKEM768 + Ed25519 | 135.9 | 316.6 | **2.316** (win) | 128.5 | **0.946** (loss) | 87.0 / 47.1 |

### AES-128-GCM records (application MB/s, higher is better)

| data | Clever | OpenSSL 4.1.0 | OpenSSL / Clever | rustls 0.23.46 | rustls / Clever |
|---|---:|---:|---|---:|---|
| 64 B | 387 | 185 | **2.115** (win) | 305 | **1.274** (win) |
| 1 KiB | 2,576 | 1,898 | **1.357** (win) | 2,187 | **1.174** (win) |
| 16 KiB | 3,903 | 4,290 | **0.908** (loss) | 3,549 | **1.092** (win) |
| 1 MiB | 3,639 | 4,281 | **0.854** (loss) | 4,173 | **0.874** (loss) |

### ChaCha20-Poly1305 handshakes (both sides in microseconds, lower is better)

| group | Clever | OpenSSL 4.1.0 | OpenSSL / Clever | rustls 0.23.46 | rustls / Clever | Clever's client / server |
|---|---:|---:|---|---:|---|---|
| X25519 + Ed25519 | 108.1 | 231.9 | **2.143** (win) | 99.8 | **0.923** (loss) | 69.0 / 37.4 |
| X25519MLKEM768 + Ed25519 | 134.0 | 310.5 | **2.317** (win) | 126.5 | **0.945** (loss) | 85.6 / 46.7 |

### ChaCha20-Poly1305 records (application MB/s, higher is better)

| data | Clever | OpenSSL 4.1.0 | OpenSSL / Clever | rustls 0.23.46 | rustls / Clever |
|---|---:|---:|---|---:|---|
| 64 B | 142 | 86 | **1.645** (win) | 146 | **0.967** (tie) |
| 1 KiB | 645 | 679 | **0.947** (loss) | 685 | **0.939** (loss) |
| 16 KiB | 1,367 | 1,086 | **1.258** (win) | 994 | **1.375** (win) |
| 1 MiB | 1,331 | 1,071 | **1.242** (win) | 1,020 | **1.303** (win) |

## How the measurements were made

- **Workload.** Both sides of a fresh TLS 1.3 connection run in memory
  with one key exchange group, an Ed25519 leaf, a single Ed25519 CA and
  hostname verification for localhost. The measurement includes randomness,
  both Finished messages and all transfers. Server keys are prepared once.
  No tickets, resumption or client authentication are enabled. Clever
  uses zero certificate time, disabling the validity check. The other
  libraries use their normal clocks.
- **Records.** The client seals, transfers and the server opens all
  application bytes on an established pair. A 1 MiB stream spans 64
  records. MB/s counts decimal megabytes of plaintext. Clever prepares
  AES-GCM schedules at key installation and reuses each until that
  direction changes keys. Record timing excludes connection setup.
- **Builds.** Clang compiled the native driver with `-O3 -mcpu=native`.
  AES uses the shipped C translation unit (`out/dist/clever_tls13.c`).
  For ChaCha, [the build script](bench/native.sh) forces the AES preference
  probe to false in a temporary copy, retaining other CPU acceleration.
  Clever offers both suites and the driver checks the selection. OpenSSL
  over a BIO pair and rustls with aws-lc-rs 1.19.0 each enable only the
  measured suite. The Rust shim uses release mode, native CPU, LTO and
  one code generation unit.
- **Timing.** The driver checks a handshake and compares the received
  plaintext before timing. All three libraries share a process and rotate
  order each round. Each gets approximately 150 ms of thread CPU time per
  round in batches of roughly 1 ms. Each displayed time or throughput is
  the median over the rounds. Client and server times exclude some driver
  work. The suites ran separately on December 20, 2026, with user-interactive
  QoS and no host load threshold. Shared-host scheduling and CPU frequency
  can affect the results.

### Default handshake comparison

This comparison is an unpublished historical measurement. The paired data
and runner are unavailable, so the reproduction steps below cover only the
suite and Wasm tables.

The separate test alternated the original and updated builds for 16 pairs,
reversing their order on each pair. Both used the same AES benchmark driver,
130 ms per group per build, with the ordinary constructors. Against C
regenerated from `6e2dbf0`, the median paired time change was +0.093% on
X25519 and 0.000% on X25519MLKEM768. Changes this small are within the
observed run-to-run variation.

## WebAssembly

Both modules negotiate ChaCha20-Poly1305. Node v24.14.1 ran 15 alternating
rounds using elapsed time. The numerator is the LLVM build's time.

| workload | --direct | LLVM route | LLVM / --direct |
|---|---:|---:|---|
| handshake X25519 | 346.4 us | 328.0 us | **0.948** (LLVM faster) |
| handshake X25519MLKEM768 | 430.2 us | 379.6 us | **0.881** (LLVM faster) |
| records 64 B | 71.2 MB/s | 25.7 MB/s | **2.773** (--direct faster) |
| records 1024 B | 371.4 MB/s | 234.8 MB/s | **1.584** (--direct faster) |
| records 16384 B | 720.8 MB/s | 645.8 MB/s | **1.115** (--direct faster) |
| records 1048576 B | 744.6 MB/s | 672.5 MB/s | **1.108** (--direct faster) |

## Reproduce

The paired native summaries are in [aes.txt](bench/results/aes.txt) and
[chacha.txt](bench/results/chacha.txt). The [Wasm comparison](bench/results/wasm.txt)
uses the same source. The older `native.txt` predates schedule caching.

```sh
bench/run.sh 15 150
python3 -I bench/report.py bench/results/aes.txt
python3 -I bench/report.py bench/results/chacha.txt bench/results/wasm.txt
```
