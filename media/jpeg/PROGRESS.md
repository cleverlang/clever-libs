# media/jpeg hill-climb (branch `perf/c2-lib-jpeg`)

Metric: retired instructions and cycles per pixel, single thread, Apple M5 Max, minimum over
rounds, codecs alternating in process (`media/jpeg/bench/ab.sh`). The Mac is shared with 20+
agents, so wall time is not used for decisions; cycles still carry a few percent of noise,
instructions are exact. Rival: libjpeg-turbo 3.2.1, NEON, `-O3 -mcpu=native`. Every measured
output is compared with libjpeg-turbo's byte for byte before it counts. Geomeans are over the
11 images of `bench/corpus.c`.

| State | M5 decode vs turbo | M5 decode vs baseline | insn vs baseline | M5 encode q85 vs turbo | encode insn vs baseline |
|---|---:|---:|---:|---:|---:|
| baseline `bad5ac5` | 0.959x | 1 | 1 | 1.064x | 1 |
| 1. signed IDCT | 1.021x | 1.055x | 1.076x | | |
| 2. + pair tables, vector dequantization | 1.119x | 1.143x | 1.122x | | |
| 3. + color and upsampling | 1.186x | 1.205x | 1.175x | | |
| 4. + progressive scans | 1.240x | 1.273x | 1.226x | | |
| 5. + signed FDCT | | | | 1.144x | 1.089x |
| 6. + one-step quantizer rounding | | | | 1.161x | 1.112x |

(Rows 1 to 3 and 5 are one run each of 4 or 5 rounds; the last value in each column is the
final 6-round run. Cycles on this machine moved by several percent between runs.)

Zen 5 (`clevergcp`, a VM with no hardware counters: pinned wall time, libjpeg-turbo 3.2.1 AVX2):

| | vs turbo | vs baseline |
|---|---:|---:|
| decode | 1.090x | 1.065x |
| encode q85 | **0.709x** | 1.071x |

Per-image numbers: `media/jpeg/BENCHMARKS.md`. Workspace: the fixed part grew by 32 KB (38,656 to
71,424 bytes) for the pair tables. Peak RSS of one call (`/usr/bin/time -l`), baseline and now:
decode thumbnail 1.91 / 1.98 MB, 4K 27.22 / 27.27, 1080p progressive 14.00 / 14.05; encode 4K
28.80 / 28.83. Blood's `image` was not
benchmarked (no Blood toolchain was set up here), so there is no claim against it.

## Bottlenecks found and wins

1. **IDCT: signed widening products.** Profile: the scan loop (Huffman + IDCT) is 77% of a
   4:2:0 decode and 89% of a 4:4:4 one. The IDCT biased every input (`x ^ 0x8000`) and carried
   correction constants because the language once had only unsigned widening multiplies.
   `mulWideSLo/Hi` (SMULL/SMLAL) remove both.
2. **Huffman: pair tables.** The decoder is bound by the chain lookup, load, shift (about 7
   cycles a symbol) and an extra iteration for EOB. One 10-bit lookup now gives up to two
   coefficients and the EOB. Dequantization moved from a scalar multiply per coefficient to
   the IDCT's loads.
3. **Color and upsampling.** The high-half widening compiled to `TBL`; h2v2 computed each
   column sum three times; clamping took two instructions a lane vector. Fixed by a plain zip,
   sums carried between steps, and luma biased by 0x7F00 so that the saturating add clamps.
4. **Progressive** (0.844x to 1.213x of turbo). Refinement walked 63 coefficients a block and
   branched on random bits; now a SIMD nonzero mask, bit operations, and a branch-free
   correction. EOB runs are skipped at once; first scans use pair tables; the stored path
   uses the sparse IDCT.
5. **FDCT: signed products**, as in 1.
6. **Quantizer.** `mulHi` then a rounding doubling high multiply is exact with no correction
   term (all 255 quantizers x 24,000 magnitudes, `tests/c/quantcheck.c`). It saves a load and an add
   a row, and on x86 `PMULHRSW` replaces a 32-bit multiply expansion.

## Tried and reverted

- Filling the Huffman lookup by runs of equal values: 0.3% more instructions on the thumbnail.
- No pair tables for small files: a tie on the 256x256 thumbnail, so no special case.

## What is left

- **Encoding on x86-64 is behind libjpeg-turbo** (0.709x). `fdctQuant` is 60 to 70% of it: one block at
  a time in 128-bit lanes, where turbo uses 256-bit `PMADDWD`. Two blocks per call in 16-lane vectors
  is the next step.
- 256x256 thumbnail decoding is a tie (0.995x M5, 0.982x Zen 5).
