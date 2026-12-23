# crypto/wg against Blood's `wireguard`: progress

Branch `perf/beat-blood-wg`. Blood 0.0.19 `benches/wireguard`; the same workload on this library
is `crypto/wg/bench/blood/race.c` (same keys, same packets, same digest line at every size
compared: 127 sizes from 0 to 65535 bytes).

## Where it stands

Zen 5 (EPYC 9B45, one core, `clang -O3 -march=x86-64-v3`), ns for one packet sealed and opened, as
Blood's `bench N SIZE`; medians of 7 or 11 interleaved rounds, digests equal. "Before" is the
`dist/` this branch started from.

| bytes | before | now | Blood | Go x/crypto | OpenSSL 4.1.1 | now against Blood |
|---:|---:|---:|---:|---:|---:|---|
| 0 | 412 | **194** | 285 | 352 | 409 | 1.47x faster |
| 64 | 445 | 399 | **369** | 381 | 713 | **8% slower** |
| 256 | 769 | 520 | 505 | **473** | 772 | **3% slower** |
| 512 | 905 | 694 | **640** | 673 | 1049 | **8% slower** |
| 1420 | 2303 | 1433 | **1299** | 1464 | 1532 | **10% slower** |
| 16384 | 17566 | 9984 | 11241 | 12454 | **7091** | 1.13x faster |
| 65535 | 66412 | **35125** | 44046 | 48421 | 35518 | 1.25x faster |

Full handshake, the four messages' work on both sides: **157.1 us**, Blood 182.4 us (1.16x faster),
before 162.1 us. X25519 alone: 22.1 us; OpenSSL's 25.2 us, Go's 62.5 us.

**Not reached: Blood from 64 to 1420 bytes; Go at 64, 256 and 512; OpenSSL at 16 KiB** (its
AVX-512 path, where the CPU has one; this library's C is built for AVX2). Part of the distance to
Blood is stack erasure, which clever 0.4 adds to every export that handled a secret and which
stays on. In a scratch build of a sibling version without it, 64 bytes took 377 ns where Blood took
371, 256 bytes 484 against 504, and 1420 bytes 1378 against 1301: at 1420 it is not the main
reason.

Mac (M5 Max, load average 80, so noisy; `BENCHMARKS.md` has every row), seal and open as whole
tunnel calls: wireguard-go 27 wins of 27; BoringTun 15 wins, 5 ties, 7 losses. The handshake wins
by 1.3x to 1.8x; the losses are encap of 512 and 1420 bytes, decap of 16384, encap + decap of 64,
512 and 4096, and `mac1-generate`. The recorded run before this branch, on a quieter machine and
without stack erasure, had 27 of 27 against both. **A regression on the Mac:** encap of 512 bytes, 644
to 718 ns (best of 15 rounds each); the old nine-block pass suited that size and that core better.

Checks on the committed `dist/`: `tests/run.sh --full` passed (83 laws, 32 exports
`@noabort(strict)` under `CLEVER_TV=strict`, 0 trap sites, 0 `unsafe`, vectors, BoringTun interop,
fuzzing, both wasm modules, 22 planted bugs all caught). Also, outside the gate: 21,005 messages
(every length from 0 to 4200, five aad lengths) equal to the old `dist/`, each rejected once
tampered with.

## What was done

Times are Zen 5, seal / open, ns, unless said.

| Change | Effect |
|---|---|
| ChaCha20 in 8-lane batches, two at once, for messages above 192 bytes | 16 blocks in 250 ns; one batch of 8 takes 165: the rounds wait on latency |
| Rotations by 16 and 8 as byte shuffles | clang spread the shift form into 28 shuffles instead of 16 |
| Poly1305 as two chains, h = A r^L + B | 14.8 to 8.6 cycles a block |
| `slotFind`, `replayFresh`, `tick`: no call inside an index | each copied the 2 KiB state; decap made six copies. 64 B open 287 to 207 |
| Poly1305 blocks spread between the quarter rounds, not a round's worth in one place | 16 blocks + 88 of Poly1305: 376 to 275 ns; 16 KiB 5564/5765 to 4613/4686 |
| Opening: block 0 in general registers beside the first vector pass; authentication starts in it (256 to 959 bytes) | 256 B open 293 to 239 |
| The same block for sealing 449 to 512 bytes: one pass, not two | 512 B, the pair: 949 to 682 |
| One loop body a pass (20 + 40, 40 + 40 blocks) | seal and open in turn, 1420 B: 1433 to 1404 |
| Empty packet: one block | 408 to 191 for the pair |
| Divsteps on packed words | the handshake, with the two below: 174.7 to 157.1 us |
| One inversion for the two ladders of a message | |
| The comb inverts with safegcd; its table select written out | public key 13.5 to 9.4 us |

## What did not help

- Poly1305 in four AVX2 lanes (radix 2^26): bound by latency, no better than one scalar chain.
- 24 or 32 ChaCha20 blocks a pass: no cheaper a block than 16. Other orders of the quarter
  rounds: the same or worse.
- A branch or the powers of r inside the round loop: 180 ns a pass, or twice the time.
- X25519 as one vector ladder for both results (radix 2^25.5, four lanes): 29 us for two against
  42 on Zen 5, but 48 to 115 us against 50 on the M5. Radix 2^51: 30 us against 21 on Zen 5.
- 64 bytes as two scalar blocks one after the other: 11 ns better on Zen 5 for the pair, 130 worse on
  the M5.
- Running the same two kernels in both directions, the unused Poly1305 thrown away, so that both
  paths stay in the decoded-instruction cache: 2 to 3% better at 1420 on Zen 5, 11% worse on the M5.

## Open

- A tunnel that seals and opens in turn pays about 65 ns at each turn on Zen 5 at 1420 bytes, more
  than either call alone shows; the kernels' size is the likely cause (no hardware counters on
  the machine to prove it).
- The 1 KiB keystream buffer is declared without alignment, and Clever has no way to ask for one
  (an array of vectors cannot be passed to a function): opening 1420 bytes moved between 704 and
  772 ns with the frame layout alone.
- No batched API: the time went to single packets.
- BLAKE2s and the replay window's logic were not changed: they already won.
- A Mac run on a quiet machine.
