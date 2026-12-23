# lib-pq speed sprint

Branch `perf/c2-lib-pq`. Baseline is commit `6492737`: the starting source plus the compile fix below.
Compiler is Clever 0.4.2.

- **Zen 5** (AVX-512 build): nanoseconds, interleaved A/B on one pinned core, 7 rounds. A baseline-against-itself run agrees to about 0.1% on most rows; ML-DSA signing varies 3-8%.
- **Mac M5 Max** (NEON build): retired instructions. The machine was too loaded (load average 130-350) for wall times to mean anything.
- `perf` is not installed on the Zen 5 host, so there are no instruction counts there.

## Landed

### 0. Source builds with Clever 0.4.2
0.4.2 rejects `Secret` on constants. The label came off 12 public constants (zero placeholders and SHA-2 initial values).

### 1. Eight-way Keccak in 512-bit registers (AVX-512 build only)
**Bottleneck:** "eight-way" SHAKE ran two four-way permutations and copied state between layouts. ML-KEM and ML-DSA sampled at most four streams at a time.

**Change:** one permutation holds all eight states in 25 registers. It now drives:
- SLH-DSA SHAKE trees
- ML-KEM matrix and noise sampling, with H(ek) hashed in spare lanes during encapsulation and key preparation
- ML-DSA matrix, secret and mask sampling; ML-DSA-44 masks cover two signing attempts per batch

| Zen 5, ns | baseline | now | speedup |
|---|--:|--:|--:|
| ML-KEM-768 keygen | 6,075 | 5,440 | 1.12x |
| ML-KEM-768 encaps | 6,506 | 4,334 | 1.50x |
| ML-KEM-768 decaps | 7,158 | 6,333 | 1.13x |
| ML-KEM-1024 keygen | 7,818 | 6,859 | 1.14x |
| ML-KEM-1024 encaps | 8,587 | 6,193 | 1.39x |
| ML-KEM-1024 decaps | 9,552 | 8,597 | 1.11x |
| ML-DSA-44 keygen | 10,749 | 9,107 | 1.18x |
| ML-DSA-44 sign | 38,393 | 35,693 | 1.08x |
| ML-DSA-44 verify | 12,236 | 10,981 | 1.11x |
| ML-DSA-65 keygen | 19,926 | 16,373 | 1.22x |
| ML-DSA-65 sign | 53,116 | 46,800 | 1.13x |
| ML-DSA-65 verify | 19,176 | 16,382 | 1.17x |
| ML-DSA-87 keygen | 28,205 | 22,610 | 1.25x |
| ML-DSA-87 sign | 66,377 | 58,522 | 1.13x |
| ML-DSA-87 verify | 29,092 | 24,210 | 1.20x |
| SLH-DSA-SHAKE-128f keygen | 221,824 | 122,986 | 1.80x |
| SLH-DSA-SHAKE-128f sign | 10,832,577 | 6,171,716 | 1.76x |
| SLH-DSA-SHAKE-128f verify | 355,500 | 234,481 | 1.52x |
| SLH-DSA-SHAKE-256f keygen | 855,184 | 460,467 | 1.86x |
| SLH-DSA-SHAKE-256f sign | 34,656,900 | 19,681,840 | 1.76x |
| SLH-DSA-SHAKE-256f verify | 543,507 | 345,247 | 1.57x |

SLH-DSA-SHA2 does not use Keccak and is unchanged. Geometric mean over all 27 measured operations, SHA2 included: 1.24x.
The Mac build does not use this path: 1.0000x instructions on the 15 ML-KEM and ML-DSA operations.

These rows were measured just before the last bounds-check cleanup. The final code measured 1.242x on the same 27 operations.

## Not done yet
- No comparison against OpenSSL, liboqs or pqclean has been run in this sprint. Every speedup here is against our own baseline.
- RSS has not been measured.
- `dist/` has not been regenerated, so it does not contain these changes and the `dist/` step of `tests/run.sh` will fail.
- `tools/sites.py --target wasm` reports one site under 0.4.2, in `pq_slhdsa_sha2_128s_sign_internal`. The baseline source reports the same one.
