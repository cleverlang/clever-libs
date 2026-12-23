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

### 2. Hash the encapsulation key in the third Keccak lane (NEON build)
**Bottleneck:** H(ek) took 9 to 12 single permutations per encapsulation. On M5 a single permutation costs about as much as a two-way one, and a three-way one only about 30% more.

**Change:** while the matrix sampler expands two polynomials, the third lane hashes `ek`. Encapsulation and encapsulation-key preparation use it.

| M5 Max, 25 interleaved rounds | baseline cycles | now | baseline ns | now | speedup (ns) |
|---|--:|--:|--:|--:|--:|
| ML-KEM-768 encaps | 23,387 | 20,879 | 10,200 | 9,108 | 1.12x |
| ML-KEM-1024 encaps | 35,403 | 31,388 | 15,443 | 13,690 | 1.13x |

Retired instructions barely move (+1.0% and -2.1%): the gain is from running more of them in parallel, so cycles are the signal here.
The absolute times are inflated by the machine load. Interleaving keeps the ratio usable, and cycles agree with it. Zen 5 is unchanged.

## Against other libraries, Zen 5
`bench/c/bench_pq.c`, one pinned core, 5 rounds, commit `e427984`. Ratios above 1 mean clever-pq is faster.

| Operation | clever-pq | OpenSSL 4.1.1 | liboqs 0.16.0 |
|---|--:|--:|--:|
| ML-KEM-768 keygen | 5.63 us | 5.83x | 1.04x |
| ML-KEM-768 encaps | 4.31 us | 4.91x | 1.52x |
| ML-KEM-768 decaps | 6.66 us | 4.93x | 1.31x |
| ML-KEM-1024 keygen | 6.93 us | 7.17x | 1.14x |
| ML-KEM-1024 encaps | 6.26 us | 4.60x | 1.43x |
| ML-KEM-1024 decaps | 8.63 us | 5.09x | 1.37x |
| ML-DSA-44 keygen | 9.26 us | 2.83x | 1.24x |
| ML-DSA-44 sign | 36.61 us | 2.44x | 1.14x |
| ML-DSA-44 verify | 11.19 us | 1.70x | 1.17x |
| ML-DSA-65 keygen | 16.60 us | 3.71x | 1.23x |
| ML-DSA-65 sign | 54.58 us | 2.58x | 1.21x |
| ML-DSA-65 verify | 16.39 us | 1.77x | 1.32x |
| ML-DSA-87 keygen | 22.87 us | 2.68x | 1.32x |
| ML-DSA-87 sign | 58.00 us | 2.57x | 1.21x |
| ML-DSA-87 verify | 24.47 us | 1.89x | 1.30x |

The narrowest lead is ML-KEM-768 keygen, 1.04x over liboqs.

## Next bottlenecks
- Zen 5 ML-KEM-768 keygen: H(ek) is 9 single permutations and the ninth matrix polynomial 3 more, together about half the time.
- Mac ML-DSA signing: two-way mask sampling could use the three-way permutation; the inverse NTT is the largest non-Keccak cost.

## Not done yet
- No library comparison on the Mac (too loaded for wall times), none for SLH-DSA, and none against pqclean.
- RSS has not been measured.
- `dist/` does not contain these changes. `tools/dist.sh` fails with 0.4.2 at the Wasm step: the abort proof is rejected for the SLH-DSA signing exports and several SLH-DSA job functions. The untouched baseline fails on the same 54 functions, so this is not caused by the sprint. The two native C profiles generate and prove clean. So the full `tests/run.sh` gate has not passed.
- `tools/sites.py --target wasm` points at the `hedged: Bool` argument of `pq_slhdsa_sha2_128s_sign_internal`. The baseline source gives the same report.
- The Lean proofs build. Wasm tests and the differential fuzzers have not been run.
