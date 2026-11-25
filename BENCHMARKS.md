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
  lengths (64, 512, 4096 and 16384 are multiples of 16 and 1420 is the MTU, so nobody pads;
  BoringTun never pads). Before timing, each implementation's decrypted output is compared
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
- There is one recorded run. The rows nearest the line are `mac1-generate` against BoringTun
  (1.03x, with rounds from 0.96x), decap of 64 bytes (1.05x) and encap+decap of 64 bytes (1.06x,
  with rounds from 0.99x): call those close.

## Results


- date: 2026-11-25T02:41:22Z
- machine: Apple M5 Max, macOS 27.3, 18 cores
- commit: 3e1058b; dist/clever_wg.c sha256 b2cc0df560ef04b4
- clever-wg: Apple clang version 21.0.0 (clang-2100.3.34.2), -O3 -mcpu=native
- BoringTun 0.7.1 (crates.io): rustc 1.98.1 (48a229cea 2026-09-01), --release, -C target-cpu=native, lto=fat, codegen-units=1
- wireguard-go v0.0.0-20261024220952-b3bc704ef0ee: go1.27.4 darwin/arm64
- rounds: 15 of about 100 ms per row and implementation, order rotated each round
- load average at start: { 7.32 17.26 15.74 }
- load average at end: { 2.94 10.75 13.28 }

### Noise_IKpsk2 handshake

| Row | clever-wg | BoringTun | ratio (min..max) | | wireguard-go | ratio (min..max) | |
|---|---:|---:|---:|---|---:|---:|---|
| full | 104.90 us | 136.64 us | 1.30x (1.17..1.32) | WIN | 318.52 us | 3.03x (2.74..3.08) | WIN |
| initiator-create | 23.81 us | 29.03 us | 1.22x (1.18..1.26) | WIN | 68.64 us | 2.84x (2.70..3.08) | WIN |
| responder-consume+create | 52.72 us | 68.67 us | 1.30x (1.29..1.38) | WIN | 159.98 us | 3.03x (2.97..3.24) | WIN |
| initiator-consume+keepalive | 29.02 us | 40.13 us | 1.38x (1.32..1.43) | WIN | 91.77 us | 3.17x (3.07..3.25) | WIN |

### Transport: encap + decap

| Row | clever-wg | BoringTun | ratio (min..max) | | wireguard-go | ratio (min..max) | |
|---|---:|---:|---:|---|---:|---:|---|
| 64 | 288.8 ns (0.22 GB/s) | 306.0 ns (0.21 GB/s) | 1.06x (0.99..1.09) | WIN | 428.2 ns (0.15 GB/s) | 1.48x (1.39..1.58) | WIN |
| 512 | 689.3 ns (0.74 GB/s) | 784.1 ns (0.65 GB/s) | 1.14x (1.13..1.16) | WIN | 1262.3 ns (0.41 GB/s) | 1.83x (1.80..1.87) | WIN |
| 1420 | 1359.5 ns (1.04 GB/s) | 1638.3 ns (0.87 GB/s) | 1.20x (1.13..1.23) | WIN | 2355.1 ns (0.60 GB/s) | 1.73x (1.65..1.80) | WIN |
| 4096 | 3162.5 ns (1.30 GB/s) | 3877.3 ns (1.06 GB/s) | 1.23x (1.12..1.23) | WIN | 6125.5 ns (0.67 GB/s) | 1.93x (1.77..1.99) | WIN |
| 16384 | 11.02 us (1.49 GB/s) | 14.84 us (1.10 GB/s) | 1.35x (1.22..1.35) | WIN | 22.99 us (0.71 GB/s) | 2.09x (1.90..2.24) | WIN |

### Transport: encap alone

| Row | clever-wg | BoringTun | ratio (min..max) | | wireguard-go | ratio (min..max) | |
|---|---:|---:|---:|---|---:|---:|---|
| 64 | 130.8 ns (0.49 GB/s) | 149.6 ns (0.43 GB/s) | 1.14x (1.12..1.21) | WIN | 191.5 ns (0.33 GB/s) | 1.46x (1.44..1.49) | WIN |
| 512 | 307.6 ns (1.66 GB/s) | 334.3 ns (1.53 GB/s) | 1.09x (1.05..1.13) | WIN | 557.9 ns (0.92 GB/s) | 1.82x (1.76..1.86) | WIN |
| 1420 | 661.9 ns (2.15 GB/s) | 750.5 ns (1.89 GB/s) | 1.13x (1.13..1.14) | WIN | 1122.6 ns (1.26 GB/s) | 1.70x (1.68..1.78) | WIN |
| 4096 | 1591.5 ns (2.57 GB/s) | 1893.8 ns (2.16 GB/s) | 1.19x (1.18..1.20) | WIN | 3015.1 ns (1.36 GB/s) | 1.89x (1.88..2.02) | WIN |
| 16384 | 5642.6 ns (2.90 GB/s) | 7372.5 ns (2.22 GB/s) | 1.30x (1.25..1.31) | WIN | 11.53 us (1.42 GB/s) | 2.03x (1.95..2.22) | WIN |

### Transport: decap alone

| Row | clever-wg | BoringTun | ratio (min..max) | | wireguard-go | ratio (min..max) | |
|---|---:|---:|---:|---|---:|---:|---|
| 64 | 165.9 ns (0.39 GB/s) | 173.6 ns (0.37 GB/s) | 1.05x (1.01..1.07) | WIN | 255.4 ns (0.25 GB/s) | 1.54x (1.50..1.56) | WIN |
| 512 | 344.7 ns (1.49 GB/s) | 417.5 ns (1.23 GB/s) | 1.21x (1.18..1.22) | WIN | 616.8 ns (0.83 GB/s) | 1.78x (1.73..1.85) | WIN |
| 1420 | 696.9 ns (2.04 GB/s) | 879.8 ns (1.61 GB/s) | 1.26x (1.21..1.30) | WIN | 1176.6 ns (1.21 GB/s) | 1.69x (1.60..1.77) | WIN |
| 4096 | 1566.3 ns (2.62 GB/s) | 1992.0 ns (2.06 GB/s) | 1.27x (1.22..1.30) | WIN | 3063.4 ns (1.34 GB/s) | 1.96x (1.89..2.01) | WIN |
| 16384 | 5579.5 ns (2.94 GB/s) | 7575.3 ns (2.16 GB/s) | 1.40x (1.34..1.40) | WIN | 11.84 us (1.38 GB/s) | 2.19x (2.03..2.23) | WIN |

### Anti-replay window (per counter)

| Row | clever-wg | BoringTun | ratio (min..max) | | wireguard-go | ratio (min..max) | |
|---|---:|---:|---:|---|---:|---:|---|
| in-order | 0.65 ns | 1.71 ns | 2.65x (2.55..2.66) | WIN | 1.29 ns | 2.01x (1.93..2.03) | WIN |
| out-of-order-256 | 0.87 ns | 1.20 ns | 1.38x (1.33..1.40) | WIN | 1.09 ns | 1.26x (1.17..1.34) | WIN |
| out-of-order+duplicates | 1.28 ns | 2.19 ns | 1.72x (1.70..1.83) | WIN | 1.33 ns | 1.05x (1.04..1.07) | WIN |

### MAC1 and cookies

| Row | clever-wg | BoringTun | ratio (min..max) | | wireguard-go | ratio (min..max) | |
|---|---:|---:|---:|---|---:|---:|---|
| mac1-verify | 129.9 ns | 206.6 ns | 1.59x (1.52..1.64) | WIN | 266.3 ns | 2.05x (1.95..2.14) | WIN |
| mac1-verify+cookie-reply | 842.5 ns | 985.8 ns | 1.17x (1.16..1.19) | WIN | 1434.9 ns | 1.70x (1.69..1.86) | WIN |
| mac1+mac2-verify | 531.2 ns | 622.3 ns | 1.17x (1.16..1.20) | WIN | 803.3 ns | 1.51x (1.50..1.65) | WIN |
| cookie-reply-consume | 177.1 ns | 315.0 ns | 1.78x (1.64..1.86) | WIN | 265.0 ns | 1.50x (1.38..1.51) | WIN |
| mac1-generate | 201.4 ns | 207.0 ns | 1.03x (0.96..1.05) | WIN | 257.4 ns | 1.28x (1.19..1.30) | WIN |

### Tally

| Against | wins | ties | losses |
|---|---:|---:|---:|
| boringtun | 27 | 0 | 0 |
| wireguard-go | 27 | 0 | 0 |
| total | 54 | 0 | 0 |
