# Benchmarks

clever-wg against Cloudflare's BoringTun 0.7.1 (Rust) and wireguard-go, in one process, on one
core. Everything below the next heading is made by `bench/report.py` from
`bench/results/native.txt`, the raw log of the last recorded run (`bench/run.sh`): every row
that was measured is in the tables, in the order it was measured, wins and losses alike.

## Method

- **Alternating paired rounds.** Each row is calibrated per implementation, then timed in
  rounds; the order of the three rotates every round. The ratio of a row is the median over
  the rounds of (competitor's ns / clever-wg's ns in the same round); the range is the
  smallest and largest round. Times shown are medians.
- **The rule, fixed before the first recorded run** (in `bench/report.py`): ratio of 1.02 or
  more WIN, 0.98 or less LOSS, in between tie.
- **Identical work, checked.** Same packet sizes, same valid IPv4 payload, same ciphertext
  lengths (64, 512, 4096 and 16384 are multiples of 16 and 1420 is the MTU, so nobody
  pads). Before timing, each implementation's decrypted output is compared
  with the payload, and the three must give the same replay verdicts. Inside the timed loops
  every result is checked (a length, a tunnel result, a verdict).
- **Each in its own terms.** Every loop runs inside its implementation's language, so no call
  across a language boundary is inside a measured operation. Clever's C is included in the
  benchmark's translation unit, BoringTun is built with fat LTO, and wireguard-go's loops are
  in its own package (`bench/go/zz_bench.go`, added to a verbatim copy).
- **Handshake.** All three precompute the static-static DH and the mac1 keys per peer, take
  ephemeral keys from the OS (`getentropy`), read the clock, check mac1 on both messages and
  build the session keys; the initiator's last step also seals the keepalive, because
  BoringTun's response handling does. BoringTun's responder consumes and creates in one call,
  so that is one row. BoringTun gets a rate limiter that never trips. wireguard-go's responder
  has its flood timer and last timestamp reset between handshakes (its timestamps move in
  16 ms steps), outside the timed part.
- **Transport.** BoringTun's and clever-wg's public per-packet calls, on one thread:
  `Tunn::encapsulate` / `decapsulate`, `wg_encap` / `wg_decap`. wireguard-go has no such
  call: its loop runs the bodies of `RoutineEncryption`, `RoutineDecryption` and
  `RoutineSequentialReceiver` (index lookup, AEAD, replay filter, IP length, allowed-IP
  lookup) without its queues, worker pools, timers and TUN writes, so the rows are its
  per-packet crypto path, not its throughput as a daemon. BoringTun and wireguard-go copy the
  payload into the packet buffer before sealing (their APIs seal in place); clever-wg reads
  it from where it is. wireguard-go opens in place.
- **Replay window.** BoringTun's validator is private: the benchmark includes its text,
  extracted verbatim from the fetched crate at build time, without the mutex its session puts
  around it. Its window is 1024 counters, clever-wg's 1984, wireguard-go's 8128; every
  sequence stays inside the smallest.
- **MAC1 and cookies.** BoringTun: `RateLimiter::verify_packet` and `Tunn::decapsulate`.
  Cookie replies: BoringTun and clever-wg derive the nonce with keyed BLAKE2s of a counter,
  wireguard-go draws it from `crypto/rand`. `mac1-generate` is the keyed BLAKE2s-128 of 116
  bytes from a raw key (BoringTun's is private: the same three calls on the same `blake2`
  crate).

## What this does not show

- One machine (Apple M-series, macOS) and one core. On x86-64 with AVX2 or AVX-512, ring's
  and wireguard-go's assembly is a different opponent; nothing here speaks for it.
- The host was shared: other builds ran on other cores (the load averages are in the log). The
  lock is `cleverlang/tools/heavy.sh`, run from this repository so that nothing is written
  outside it, after waiting for the sibling repositories' locks to be free. It is this
  repository's lock: a sibling's job could still start during the run. The pairing is
  there for that; absolute numbers are the machine's under that load.
- The kernel's WireGuard, GSO/GRO batching, multi-core scaling and real networks are not
  measured.
- `bench/results/development/` holds short runs (3 to 5 rounds of 20 ms) made while
  optimizing, with the losses they showed: 7 of 54 in the first, 4 in the second. They guided the work
  (shorter ChaCha20 passes for 512 and 1420 bytes, one-pass cookie replies, RFC 6479's
  unconditional store) and are not results. Two more replay-only runs were overwritten by the
  third file and are not kept; they measured replay code that is not in the tree, and lost
  to both competitors on some rows (0.49x at worst).
- The run below was made on a machine with a load average of 80, and its rounds spread widely (some
  rows from 0.3x to 3x): the sign of a row near 1 is not settled by it. The run before it
  (`bench/results/native-2026-11-25T024122Z.txt`, load 7 to 17, the code before the wide ChaCha20
  and before clever 0.4 erased the stack) had 54 wins of 54. Nobody has yet run the present
  code on a quiet machine.

## Results


- date: 2026-12-23T16:13:55Z
- machine: Apple M5 Max, macOS 27.4, 18 cores
- commit: ca38149; dist/clever_wg.c sha256 9a4ef083ccbcac71
- clever-wg: Apple clang version 21.0.0 (clang-2100.3.34.2), -O3 -mcpu=native
- BoringTun 0.7.1 (crates.io): rustc 1.100.1 (20ddd0171 2026-11-25), --release, -C target-cpu=native, lto=fat, codegen-units=1
- wireguard-go v0.0.0-20261024220952-b3bc704ef0ee: go1.27.4 darwin/arm64
- rounds: 15 of about 40 ms per row and implementation, order rotated each round
- load average at start: { 76.91 83.84 121.64 }
- load average at end: { 75.50 82.66 117.26 }

### Noise_IKpsk2 handshake

| Row | clever-wg | BoringTun | ratio (min..max) | | wireguard-go | ratio (min..max) | |
|---|---:|---:|---:|---|---:|---:|---|
| full | 265.15 us | 492.15 us | 1.76x (1.05..2.68) | WIN | 1506.76 us | 4.73x (2.56..21.48) | WIN |
| initiator-create | 79.41 us | 94.07 us | 1.29x (0.69..3.44) | WIN | 421.08 us | 5.53x (2.35..7.78) | WIN |
| responder-consume+create | 152.48 us | 198.24 us | 1.43x (0.55..2.41) | WIN | 623.20 us | 4.26x (2.20..10.86) | WIN |
| initiator-consume+keepalive | 88.92 us | 118.37 us | 1.44x (0.60..2.10) | WIN | 753.86 us | 8.83x (1.81..24.87) | WIN |

### Transport: encap + decap

| Row | clever-wg | BoringTun | ratio (min..max) | | wireguard-go | ratio (min..max) | |
|---|---:|---:|---:|---|---:|---:|---|
| 64 | 674.1 ns (0.09 GB/s) | 650.7 ns (0.10 GB/s) | 0.80x (0.41..2.01) | **LOSS** | 969.1 ns (0.07 GB/s) | 1.56x (0.61..15.13) | WIN |
| 512 | 1563.8 ns (0.33 GB/s) | 1485.2 ns (0.34 GB/s) | 0.86x (0.47..1.32) | **LOSS** | 2699.2 ns (0.19 GB/s) | 1.63x (0.96..4.23) | WIN |
| 1420 | 3165.0 ns (0.45 GB/s) | 3824.1 ns (0.37 GB/s) | 1.02x (0.65..1.65) | tie | 8350.5 ns (0.17 GB/s) | 2.59x (0.54..5.39) | WIN |
| 4096 | 10.54 us (0.39 GB/s) | 7086.8 ns (0.58 GB/s) | 0.68x (0.28..3.29) | **LOSS** | 21.20 us (0.19 GB/s) | 1.99x (1.01..4.24) | WIN |
| 16384 | 28.94 us (0.57 GB/s) | 38.06 us (0.43 GB/s) | 1.10x (0.61..2.23) | WIN | 60.10 us (0.27 GB/s) | 1.99x (1.16..9.27) | WIN |

### Transport: encap alone

| Row | clever-wg | BoringTun | ratio (min..max) | | wireguard-go | ratio (min..max) | |
|---|---:|---:|---:|---|---:|---:|---|
| 64 | 342.8 ns (0.19 GB/s) | 333.8 ns (0.19 GB/s) | 1.00x (0.32..2.09) | tie | 551.3 ns (0.12 GB/s) | 1.70x (0.59..3.38) | WIN |
| 512 | 773.7 ns (0.66 GB/s) | 720.8 ns (0.71 GB/s) | 0.98x (0.56..1.55) | **LOSS** | 1588.9 ns (0.32 GB/s) | 1.78x (1.05..4.23) | WIN |
| 1420 | 2060.4 ns (0.69 GB/s) | 1957.5 ns (0.73 GB/s) | 0.87x (0.54..2.88) | **LOSS** | 3224.7 ns (0.44 GB/s) | 1.64x (1.21..3.81) | WIN |
| 4096 | 4431.2 ns (0.92 GB/s) | 4963.7 ns (0.83 GB/s) | 1.01x (0.54..1.73) | tie | 8988.7 ns (0.46 GB/s) | 1.93x (0.84..7.32) | WIN |
| 16384 | 16.22 us (1.01 GB/s) | 16.84 us (0.97 GB/s) | 1.14x (0.74..2.09) | WIN | 38.24 us (0.43 GB/s) | 2.23x (1.24..4.97) | WIN |

### Transport: decap alone

| Row | clever-wg | BoringTun | ratio (min..max) | | wireguard-go | ratio (min..max) | |
|---|---:|---:|---:|---|---:|---:|---|
| 64 | 393.6 ns (0.16 GB/s) | 356.3 ns (0.18 GB/s) | 1.06x (0.58..2.13) | WIN | 787.1 ns (0.08 GB/s) | 2.05x (1.27..4.83) | WIN |
| 512 | 726.2 ns (0.71 GB/s) | 1125.9 ns (0.45 GB/s) | 1.41x (0.75..3.95) | WIN | 1722.9 ns (0.30 GB/s) | 2.32x (0.88..7.08) | WIN |
| 1420 | 1635.5 ns (0.87 GB/s) | 1813.4 ns (0.78 GB/s) | 1.13x (0.43..2.31) | WIN | 3895.2 ns (0.36 GB/s) | 2.11x (0.78..3.97) | WIN |
| 4096 | 3656.2 ns (1.12 GB/s) | 3948.9 ns (1.04 GB/s) | 1.15x (0.59..2.21) | WIN | 8496.8 ns (0.48 GB/s) | 2.05x (1.57..4.17) | WIN |
| 16384 | 17.29 us (0.95 GB/s) | 17.79 us (0.92 GB/s) | 0.95x (0.67..2.31) | **LOSS** | 38.21 us (0.43 GB/s) | 2.41x (1.08..3.44) | WIN |

### Anti-replay window (per counter)

| Row | clever-wg | BoringTun | ratio (min..max) | | wireguard-go | ratio (min..max) | |
|---|---:|---:|---:|---|---:|---:|---|
| in-order | 2.23 ns | 3.49 ns | 1.42x (1.06..3.94) | WIN | 4.53 ns | 2.20x (1.27..3.03) | WIN |
| out-of-order-256 | 2.95 ns | 3.18 ns | 1.13x (0.59..1.57) | WIN | 3.19 ns | 1.06x (0.64..1.86) | WIN |
| out-of-order+duplicates | 3.10 ns | 5.47 ns | 1.80x (1.32..3.14) | WIN | 3.00 ns | 1.13x (0.76..1.77) | WIN |

### MAC1 and cookies

| Row | clever-wg | BoringTun | ratio (min..max) | | wireguard-go | ratio (min..max) | |
|---|---:|---:|---:|---|---:|---:|---|
| mac1-verify | 372.7 ns | 481.5 ns | 1.43x (0.97..1.90) | WIN | 1939.2 ns | 4.55x (2.25..17.16) | WIN |
| mac1-verify+cookie-reply | 2045.4 ns | 2092.8 ns | 1.01x (0.65..1.23) | tie | 4583.7 ns | 2.39x (1.36..3.53) | WIN |
| mac1+mac2-verify | 1292.1 ns | 1361.6 ns | 1.01x (0.70..1.46) | tie | 3254.7 ns | 2.41x (2.02..4.53) | WIN |
| cookie-reply-consume | 440.8 ns | 630.1 ns | 1.37x (1.08..1.84) | WIN | 541.4 ns | 1.24x (0.85..2.90) | WIN |
| mac1-generate | 460.4 ns | 437.2 ns | 0.94x (0.62..1.26) | **LOSS** | 1201.4 ns | 2.39x (1.30..6.45) | WIN |

### Tally

| Against | wins | ties | losses |
|---|---:|---:|---:|
| boringtun | 15 | 5 | 7 |
| wireguard-go | 27 | 0 | 0 |
| total | 42 | 5 | 7 |
