# lib-utf8 hill-climb (`formats/utf8`, branch `perf/c2-lib-utf8`)

Tool: `bench/c/ab.cpp` (interleaved rounds, best ns, retired instructions per input byte `i/B` on macOS).
Rival: simdutf 9.4.0. Speedups are simdutf time / our time; above 1 we are faster. All 64 KiB inputs unless noted.
RSS: nothing in the library allocates, so peak memory is the caller's buffers before and after.

Compiler: a copy of the `clever-0.4.3` development build (recorded in `deps/clever/COMMIT`). The released 0.4.2 gives
equal native speed but fails the gate's Wasm step (`clever wasm` scalarizes `lookup16`; also on the unchanged sources).

## Baseline (23 Dec, before any change)

| op (geomean of all corpora) | Mac M5 Max, vs simdutf NEON | Zen 5, `-march=x86-64-v3`, vs simdutf icelake (AVX-512) |
|---|---|---|
| validate-utf8 / 16 / 32 | 1.08x / 1.21x / 1.61x | 0.38x / 0.33x / 0.19x |
| 8to16 / 8to32 / 8toL1 | 1.50x / 1.21x / 1.44x | 0.49x / 0.49x / 0.48x |
| 16to8 / 32to8 / L1to8 | 1.14x / 1.33x / 1.40x | 0.44x / 0.82x / 0.53x |
| base64 encode / decode | 0.77x / 0.96x | 0.12x / 0.10x |
| len 8to16 / 16to8 / 32to8 / L1to8 | 0.20x / 0.15x / 1.05x / 0.18x | 0.05x / 0.12x / 0.32x / 0.13x |

(Mac: 64 B to 1 MiB; Zen 5: 4 KiB and 64 KiB.) Zen 5 bottleneck: every kernel is 128 bits wide.

## Wins

1. **Length functions vectorized** (`src/length.clvr`). Bottleneck: scalar loops; then clang chained all additions into
   one accumulator, so four independent ones. Mac, 64 KiB ASCII, ns before -> after (i/B), vs simdutf before -> after:
   8to16 26510 -> 1831 (4.07 -> 0.45), 0.12x -> 1.89x; L1to8 13187 -> 918 (2.07 -> 0.26), 0.15x -> 2.21x;
   16to8 39559 -> 4408 (9.0 -> 0.86), 0.13x -> 1.08x; 32to8 32394 -> 10290 (5.0 -> 2.19), 1.05x -> 3.31x.
2. **Base64 blocks, and a source tree per target** (`src/b64block.clvr`, `targets/x86`, `targets/wasm`). Bottlenecks:
   too many micro-operations a byte on the Mac (now table lookups over 64 bytes and `deinterleave`/`interleave`), and
   128-bit vectors on Zen 5 (now 32 lanes). A file in `targets/T` replaces the one of the same name in `src`;
   `dist/clever_utf8.c` holds both C versions and picks AVX2 when the compiler targets it. 64 KiB, ns before -> after:

   | | Mac M5 Max | vs simdutf NEON | Zen 5, AVX2 | vs simdutf haswell (AVX2) |
   |---|---|---|---|---|
   | encode | 4174 -> 3120 (1.05 -> 0.34 i/B) | 0.76x -> 1.00x | 5427 -> 3119 | 0.39x -> 0.67x |
   | decode | 6597 -> 5193 (1.53 -> 0.72 i/B) | 0.81x -> 1.10x | 7445 -> 3343 | 0.40x -> 0.65x to 0.88x |

   Mac decode times are noisy (shared machine); the instruction counts are not. Wasm keeps its old kernels: no change.
   Against simdutf's AVX-512 version Zen 5 is still far behind (0.12x / 0.10x at the baseline; not measured again).
3. **Validators, AVX2 lengths, new UTF-16/32 -> UTF-8 encoders** (`src/validate16.clvr`, `src/encode.clvr`,
   `src/ascii.clvr`, `targets/x86/{validate8,validate16,length,mask}.clvr`). Bottlenecks: surrogates sent the UTF-16
   validator to scalar code; 128-bit vectors on Zen 5; several compactions per block in the encoders (now one table row
   for four characters); a per-block ASCII branch that Latin text makes unpredictable (now left by arithmetic).
   64 KiB, geomean over the corpora, speedup vs simdutf before -> after:

   | | Mac M5 Max, NEON | Zen 5, vs haswell (AVX2) |
   |---|---|---|
   | validate utf8 | 1.11x -> 1.11x | 0.56x -> 1.09x |
   | validate utf16 | 0.60x -> 2.26x | 0.32x -> 0.88x |
   | validate utf32 | 1.62x -> 3.02x | 0.68x -> 1.97x |
   | 16to8 | 1.15x -> 1.39x | 0.68x -> 0.80x |
   | 32to8 | 1.22x -> 1.24x | 0.76x -> 0.86x |
   | len 8to16 / 16to8 / 32to8 / L1to8 | (win 1) | 0.13x -> 2.02x / 0.38x -> 2.19x / 0.88x -> 1.68x / 0.20x -> 1.67x |

   ns before -> after: utf16 emoji validation 47976 -> 1892 (Mac), 19422 -> 866 (Zen 5); 16to8 emoji 40844 -> 22325 (Mac),
   31967 -> 20632 (Zen 5). The Mac was loaded by other jobs: its 32to8 geomean includes a disturbed `mixed` row.
   Latin at 1 MiB on Zen 5: 16to8 245 -> 145 us, 32to8 262 -> 188 us.

   Costs, kept knowingly: 32to8 Latin at 64 KiB is slower (Mac +7 to 14%, Zen 5 +31%), where the branch predictor
   can learn the small repeated benchmark input (at 1 MiB the new code wins); 64-byte encoder inputs take 0 to 4 ns more.

   Two bugs of this work were found by the differential test before the commit and fixed: an encoder asked for more
   room than its caller guaranteed and dropped output, and the AVX2 UTF-16 validator reported the wrong position when
   a pair straddled a run of 512 units. The random cases rarely reached either, so `tests/difftest.py` now has output
   capacities close to the exact size and fixed cases with surrogate pairs across block and run ends.

## Still behind simdutf

- Mac, 64 KiB: 16to8 Latin (0.7x to 0.9x); from the earlier profile also 8to32 emoji, L1to8 Latin, 8toL1 ASCII.
- Zen 5 vs AVX2: UTF-16 validation of ASCII/Latin/CJK (about 0.7x), 16to8 of ASCII to CJK (0.5x to 0.8x), Base64, and
  8to16 / 8to32, whose kernels are still 128 bits wide. simdutf's AVX-512 version is further ahead.
- Not started: code point counting and case folding.
