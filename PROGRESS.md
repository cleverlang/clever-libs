# media/jpeg hill-climb (branch `perf/c2-lib-jpeg`)

Metric: retired instructions and cycles per pixel, single thread, Apple M5 Max, minimum over
rounds, codecs alternating in process (`media/jpeg/bench/ab.sh`). The Mac is shared with 20+
agents, so wall time is not used for decisions; cycles still carry a few percent of noise,
instructions are exact. Rival: libjpeg-turbo 3.2.1, NEON, `-O3 -mcpu=native`. Every measured
output is compared with libjpeg-turbo's byte for byte before it counts. Geomeans are over the
11 images of `bench/corpus.c`.

| State | decode: cycles vs turbo | decode: cycles vs baseline | decode: insn vs baseline | encode q85: cycles vs turbo |
|---|---:|---:|---:|---:|
| baseline `bad5ac5` | 0.959x | 1 | 1 | 1.064x |
| 1. signed IDCT | 1.021x | 1.055x | 1.076x | unchanged |

## Bottlenecks found and wins

1. **IDCT: signed widening products.** Profile: the scan loop (Huffman + IDCT) is 77% of a
   4:2:0 decode and 89% of a 4:4:4 one. The IDCT biased every input (`x ^ 0x8000`) and carried
   correction constants because the language once had only unsigned widening multiplies.
   `mulWideSLo/Hi` (SMULL/SMLAL) remove both; the sparse form's odd outputs become two
   products each (laws `sparse_constants_0..3`).
