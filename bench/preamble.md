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
  lock (`cleverlang/tools/heavy.sh`, taken in this repository, after waiting for the sibling
  repositories' locks) keeps other recorded benchmarks away, not other work. The pairing is
  there for that; absolute numbers are the machine's under that load.
- The kernel's WireGuard, GSO/GRO batching, multi-core scaling and real networks are not
  measured.
- `bench/results/development/` holds the short runs (3 to 5 rounds of 20 ms) made while
  optimizing, as they came, including the losses they showed; they guided the work (shorter
  ChaCha20 passes for 512 and 1420 bytes, one-pass cookie replies, RFC 6479's unconditional
  store) and are not results.

## Results

