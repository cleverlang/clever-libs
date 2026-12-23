# net/quic performance sprint, `perf/c2-lib-quic`

Baseline: `bad5ac5`. 0 `unsafe`; laws, strict `@noabort` exports and `Secret` types unchanged.

## Where it stands

- **Ahead of quiche and ngtcp2** on frames, varints, HTTP/3 + QPACK, Initial key derivation, and
  (quiche only) loss recovery.
- **Behind both on 1-RTT packet protection**, in every row: 0.21x to 0.72x of quiche's speed, 0.33x to
  0.85x of ngtcp2's. It is 1.1x to 3.4x faster than the baseline. Initial decryption beats quiche
  and is behind ngtcp2 (0.89x).
- quinn is not measured: the benchmark has no harness for it. Blood's `pkg/quic` was not run
  either; it wraps ngtcp2 and OpenSSL.

## Baseline and current, against the competitors

ns per operation, Apple silicon, least of 36 rounds per build, the two builds alternating. The machine
was loaded (load average about 85 to 110 on 18 cores), so differences of some 7% are noise: the h3 and
recovery code did not change. In brackets: competitor time / current time, above 1 means Clever is
faster.

| row | baseline | current | speedup | quiche | ngtcp2 |
|---|--:|--:|--:|--:|--:|
| initial/decrypt+frames-1200 | 1299.1 | 603.8 | 2.15x | 786.6 (1.30x) | 535.3 (0.89x) |
| initial/derive+decrypt+frames-1200 | 2959.5 | 2080.5 | 1.42x | 2891.6 (1.39x) | 9646.8 (4.64x) |
| initial/keys | 1560.6 | 1402.8 | 1.11x | 1798.5 (1.28x) | 8842.0 (6.30x) |
| 1rtt-chacha20/protect-64 | 1334.7 | 582.5 | 2.29x | 356.6 (0.61x) | 464.9 (0.80x) |
| 1rtt-chacha20/protect-1200 | 2161.7 | 1542.8 | 1.40x | 931.5 (0.60x) | 1254.2 (0.81x) |
| 1rtt-chacha20/protect-4096 | 4206.0 | 3562.0 | 1.18x | 2573.2 (0.72x) | 2593.8 (0.73x) |
| 1rtt-chacha20/protect+unprotect-64 | 2524.2 | 1191.0 | 2.12x | 693.0 (0.58x) | 881.9 (0.74x) |
| 1rtt-chacha20/protect+unprotect-1200 | 4415.4 | 3121.8 | 1.41x | 1999.5 (0.64x) | 2522.0 (0.81x) |
| 1rtt-chacha20/protect+unprotect-4096 | 8378.8 | 7515.9 | 1.11x | 5263.7 (0.70x) | 5289.4 (0.70x) |
| 1rtt-aes128/protect-64 | 991.7 | 291.3 | 3.40x | 60.5 (0.21x) | 96.1 (0.33x) |
| 1rtt-aes128/protect-1200 | 1207.0 | 493.6 | 2.45x | 225.3 (0.46x) | 291.7 (0.59x) |
| 1rtt-aes128/protect-4096 | 1721.9 | 910.7 | 1.89x | 632.8 (0.69x) | 770.8 (0.85x) |
| 1rtt-aes128/protect+unprotect-64 | 2056.9 | 644.0 | 3.19x | 157.6 (0.24x) | 212.3 (0.33x) |
| 1rtt-aes128/protect+unprotect-1200 | 2420.2 | 991.1 | 2.44x | 477.4 (0.48x) | 604.6 (0.61x) |
| 1rtt-aes128/protect+unprotect-4096 | 3381.5 | 1858.5 | 1.82x | 1200.8 (0.65x) | 1511.0 (0.81x) |
| frames/parse | 50.6 | 32.7 | 1.54x | 523.5 (15.99x) | 102.1 (3.12x) |
| frames/encode | 74.2 | 65.5 | 1.13x | 112.3 (1.72x) | 101.1 (1.54x) |
| varints/decode-1000 | 1876.7 | 1143.1 | 1.64x | 1227.3 (1.07x) | 2656.9 (2.32x) |
| varints/encode-1000 | 1570.5 | 1071.2 | 1.47x | 2365.0 (2.21x) | 5189.6 (4.84x) |
| h3/encode-rest | 322.7 | 316.5 | 1.02x | 376.4 (1.19x) | 355.0 (1.12x) |
| h3/decode-rest | 462.1 | 467.2 | 0.99x | 1152.0 (2.47x) | 864.3 (1.85x) |
| h3/encode-browser | 642.5 | 692.9 | 0.93x | 921.2 (1.33x) | 801.5 (1.16x) |
| h3/decode-browser | 1081.3 | 1081.2 | 1.00x | 2322.9 (2.15x) | 2005.5 (1.85x) |
| h3/encode-response | 246.5 | 244.9 | 1.01x | 318.4 (1.30x) | 260.3 (1.06x) |
| h3/decode-response | 252.2 | 255.7 | 0.99x | 808.1 (3.16x) | 484.2 (1.89x) |
| recovery/ack-step-newreno | 206.9 | 207.3 | 1.00x | 1064.3 (5.13x) | - |
| recovery/ack-step-cubic | 207.5 | 207.5 | 1.00x | 1110.4 (5.35x) | - |

## Wins

| commit | what | instructions per operation |
|---|---|---|
| eb85d5f | packet protection: smaller stack frames, so a smaller secret wipe (65536 to 32768 B); Poly1305 reads the ciphertext in place; the Initial salt's HMAC state is a constant; a failed open reuses its header mask | AES protect 64 B 6700 to 3777, 1200 B 10017 to 6858; Initial secrets + keys 20998 to 16785 |
| e0440c9 | varints written by size and in fours; ACK ranges decoded and encoded four at a time | varint decode 23635 to 15246, encode 19332 to 15303; frames parse 822 to 622, encode 1379 to 1081 |
| 471fe74 | ChaCha20 rounds and AES rounds in separate small frames: wipe 20480 B (protect), 24576 B (unprotect) | AES protect 64 B 3777 to 2678, 1200 B 6858 to 5763; ChaCha 64 B 6857 to 5762, 1200 B 17460 to 16898; ChaCha 4096 B 43937 to 44432 (1% worse) |

## The secret wipe

Clever wipes the stack below every export that handles secrets, by a static estimate of the deepest
call chain. The wipe is still on. It is smaller because the estimate, and the real stack use, are.

| build | deepest real use, baseline | current | current wipe |
|---|--:|--:|--:|
| -O1, -O2, -Os (and -Oz without AES hardware) | 3288 B | 2776 B | 20480 / 24576 B |
| -O0 | 138768 B | 67800 B | 20480 / 24576 B |

(Current figures: the build before the last split of the ChaCha rounds; the final one was measured at
-O1 and -O2 without AES hardware, 2496 B, and -O3, 2304 B.) **At -O0 the wipe does not cover the
stack; it did not at the baseline either (65536 B).** Build the C with optimization.

## Verification

- Final tree, every step of the fast tier of `tests/run.sh`, run as concurrent parts: 155 of 155 laws proven; 70 strict
  exports, no trap sites; vectors against OpenSSL, sanitizers, a build without AES hardware, wasm,
  interop with quiche, 200000 fuzz cases (94.8 M checks), 0 failures.
- Old and new builds give the same bytes on seeded random packets, frames and varints (Mac and Zen 5).
- Linux x86-64 (Zen 5): vectors, rules, recovery, 60000 fuzz cases, 0 failures. No timings taken there.
- `tests/declassify.expect` changed: the declassify sites moved with the code. `put4`, `put4b`, `chacha9p`
  and `chacha9o` (24 sites) are gone, `xor576` (1) is new; the ciphertext is what they declassify.
- The `--full` tier's additions: 600000 fuzz cases under the sanitizers and 20000 interop rounds, 0
  failures; 42 of 42 planted bugs caught. The wasm fuzz ran 12000 cases, not the full tier's 30000.
- The sprint had made two planted bugs stale, and the tests missed two bugs in the new fast paths;
  `e99e655` fixes both (`rules.c`: 443 to 1691 checks).
- `tests/run.sh` itself was not run: its steps were, as concurrent parts. `BENCHMARKS.md` is not
  regenerated.

## Next

1. 1-RTT at small sizes is fixed cost, mostly the wipe: `protect`, `aeadSeal`, `gcmCtrHash` and the
   toolchain's `aesEncRound` reference body (6 KB in the estimate, one instruction in practice).
2. Compiler asks: leave hardware-backed intrinsics' reference bodies out of the estimate; a faster
   `clv_memset` in the freestanding runtime (about 11 B per instruction).

Tried and dropped: decoding Huffman four symbols at a time (2 to 5% fewer instructions, no cycle gain);
the received tag as two words (72 B off the estimate, too little for the next 4 KiB step).
