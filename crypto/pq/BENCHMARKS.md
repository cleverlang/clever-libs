# clever-pq benchmarks

Current measurements of **clever-pq** against every competing library we could build, for all three NIST post-quantum standards. Interactive charts are at **[cleverlang.org/pq](https://cleverlang.org/pq)**. Every number here comes from a raw log in [`bench/results/`](bench/results/). [`tools/gen_charts.py`](tools/gen_charts.py) parses them and draws every chart, except the rscrypto section, which quotes its two logs directly.

**How to read the ratios.** Every ratio is a speed: **higher = faster**.

- **All charts, and the SLH-DSA vs all libraries table:** OpenSSL median ÷ library median, so OpenSSL is `1.00×` and every library is compared with every other (the SLH-DSA multi-thread numbers are also relative to OpenSSL 1 thread; the ML-KEM / ML-DSA chart is the geomean over every operation).
- **Every other table:** competitor time ÷ clever-pq time, so above `1.00×` means clever-pq is faster.

**Contents**

- [Overview](#overview)
- [SLH-DSA (FIPS 205) vs all competing libraries](#slh-dsa-fips-205-vs-all-competing-libraries)
- [SLH-DSA: all 12 parameter sets, multi-thread Signer and WebAssembly](#slh-dsa-all-12-parameter-sets-multi-thread-signer-and-webassembly)
- [ML-KEM (FIPS 203)](#ml-kem-fips-203-vs-openssl-liboqs-rustcrypto-and-libcrux)
- [ML-DSA (FIPS 204)](#ml-dsa-fips-204-vs-openssl-liboqs-and-rustcrypto)
- [ML-KEM and ML-DSA vs rscrypto, with prepared keys](#ml-kem-and-ml-dsa-vs-rscrypto-with-prepared-keys)
- [WebAssembly](#webassembly)
- [Methodology and raw logs](#methodology-and-raw-logs)

## Overview

Each geomean is competitor time ÷ clever-pq time over every operation the competitor implements: KeyGen, Sign and Verify for SLH-DSA and ML-DSA, and KeyGen, Encaps and Decaps for ML-KEM. All builds here are the shipped, fault-hardened ones. Interactive versions of every chart: **[cleverlang.org/pq](https://cleverlang.org/pq)**.

| Suite | Hardware | Compared against | Geomean speedup |
|---|---|---|---:|
| SLH-DSA, 12 sets | Apple M5 Max | fastslhdsa 0.1.0 (36/36 ops faster, 1.15–1.64×) | **1.33×** |
| SLH-DSA, 12 sets | AMD EPYC 9B45 (Zen 5) | fastslhdsa 0.1.0 (36/36 ops faster, 1.02–1.19×) | **1.09×** |
| SLH-DSA, 12 sets | WebAssembly (direct emitter) | fastslhdsa 0.1.0 (36/36 ops faster, 1.54–3.45×) | **2.19×** |
| SLH-DSA, 12 sets | WebAssembly (LLVM SIMD128) | fastslhdsa 0.1.0 (36/36 ops faster, 1.54–2.54×) | **1.95×** |
| ML-KEM + ML-DSA | Apple M5 Max | OpenSSL 4.1.0 (15 ops) | **3.74×** |
| ML-KEM + ML-DSA | Apple M5 Max | liboqs 0.16.0 (15 ops) | **1.97×** |
| ML-KEM + ML-DSA | Apple M5 Max | RustCrypto (15 ops) | **5.57×** |
| ML-KEM | Apple M5 Max | libcrux 0.0.11 (6 ops) | **1.50×** |
| ML-KEM + ML-DSA | Apple M5 Max | rscrypto 0.14.0, typed keys (15 ops) | **1.49×** |
| ML-KEM + ML-DSA | AMD EPYC Zen 5 | rscrypto 0.14.0, typed keys (15 ops) | **1.76×** |
| ML-KEM + ML-DSA, prepared keys | Apple M5 Max | rscrypto 0.14.0, prepared keys (10 ops) | **1.38×** |
| ML-KEM + ML-DSA, prepared keys | AMD EPYC Zen 5 | rscrypto 0.14.0, prepared keys (10 ops) | **1.58×** |
| ML-KEM + ML-DSA | AMD EPYC 9B45 (Zen 5) | OpenSSL 4.1.1 (15 ops) | **2.79×** |
| ML-KEM + ML-DSA | AMD EPYC 9B45 (Zen 5) | liboqs 0.16.0 (15 ops) | **1.07×** |
| ML-KEM + ML-DSA | AMD EPYC 9B45 (Zen 5) | RustCrypto (15 ops) | **10.99×** |
| ML-KEM | AMD EPYC 9B45 (Zen 5) | libcrux 0.0.11 (6 ops) | **1.46×** |

## SLH-DSA (FIPS 205) vs all competing libraries

SLH-DSA-SHA2-128s against 18 other implementations: 12 on AMD EPYC 9B45 (Zen 5) and 15 on Apple M5 Max. The method follows the `fastslhdsa` `bench/compare` harness: hedged signing, a 32-byte message, 3 interleaved rounds and pooled medians. **Speed = OpenSSL 1-thread median ÷ library median**, so OpenSSL is `1.00×` and a longer bar is faster. OpenSSL has no multi-thread signer, so the multi-thread panel is also relative to OpenSSL 1 thread. The charts show one lane per library at its fastest configuration; the table below lists every configuration.

<img alt="SLH-DSA-SHA2-128s on AMD EPYC 9B45 (Zen 5): speed vs OpenSSL, library to library" src="docs/charts/slhdsa-zen5.png" width="920">

<img alt="SLH-DSA-SHA2-128s on Apple M5 Max: speed vs OpenSSL, library to library" src="docs/charts/slhdsa-m5.png" width="920">

| Speed vs OpenSSL 1 thread · median | AMD EPYC 9B45 (Zen 5) | Apple M5 Max |
|---|---:|---:|
| **Sign 1T, fault-hardened clever-pq Signer** (shipped) | **4.83×** · 23.18 ms | **1.31×** · 44.48 ms |
| **Sign multi-thread, fault-hardened clever-pq Signer** (shipped) | **21.9×** · 5.10 ms (8T) | **18.9×** · 3.09 ms (16T) |
| Sign 1T, fault-hardened fastslhdsa Signer | 4.69× · 23.82 ms | 1.07× · 54.70 ms |
| Sign 1T, clever-pq Signer, no self-checks (benchmark-only) | 9.66× · 11.58 ms | 2.51× · 23.24 ms |
| Sign multi-thread, clever-pq Signer, no self-checks (benchmark-only) | 43.8× · 2.55 ms (8T) | 36.2× · 1.62 ms (16T) |
| **Verify 1T, clever-pq** | **4.17×** · 27.1 µs | **1.84×** · 32.1 µs |
| **KeyGen 1T, clever-pq** | **7.21×** · 2.02 ms | **1.93×** · 3.96 ms |
| OpenSSL 1T (`1.00×`): Sign / Verify / KeyGen | 111.9 ms / 113 µs / 14.55 ms | 58.45 ms / 59.1 µs / 7.62 ms |

- **Shipped, fault-hardened:** clever-pq is the fastest fault-hardened signer on both machines, 1T and multi-thread. Some unhardened libraries are faster. On Zen 5 that is rust-pq with its top-tree cache at 1T and rust-pq parallel at 8T. On M5 it is rust-pq (cached and uncached) and PyCryptodome at 1T, and rust-pq parallel at 16T.
- **KeyGen and Verify** have no self-checks, so those rows are the shipped code. clever-pq has the fastest KeyGen on both machines and the fastest Verify on Zen 5. On M5, rust-pq verifies slightly faster (31.6 vs 32.1 µs).
- **Benchmark-only, no self-checks:** without the fault-hardening redundancy, clever-pq signs faster than every library on both machines. That includes rust-pq's cached and parallel modes and fastslhdsa's own benchmark-only build on M5 (2.17× at 1T, 31.6× at 16T).

> [!WARNING]
> **Fault injection: unhardened SLH-DSA signing is unsafe for keys that matter.**
> - In SLH-DSA, a single transient bit-flip during signing can leak secret key material that lets an attacker forge signatures on any message (the grafting-trees fault attack).
> - rust-pq, OpenSSL, BoringSSL, RustCrypto, liboqs and every other library in these tables except clever-pq and fastslhdsa omit per-signature fault checks. So do the benchmark-only "no self-checks" builds.
> - **Do not use unhardened SLH-DSA signing** in hardware wallets, HSMs, validator or sequencer keys, firmware or code signers, or for long-lived production keys.
> - clever-pq's public API, bindings and `dist/` always sign fault-hardened. There is no unhardened public signing path.

**Fault-hardened vs no self-checks.** Only clever-pq and fastslhdsa sign **fault-hardened**. Before releasing a signature they compute the roots twice, compare them with PK.root and verify the finished signature, which roughly doubles signing time. To compare like with like against the unhardened libraries, each machine also has rows for a **benchmark-only clever-pq build without these self-checks**. fastslhdsa publishes the same kind of build. This build is never shipped. Removing the self-checks makes clever-pq's signing 1.86–2.08× faster in the same run. Every signature it produced was checked by the unmodified hardened clever-pq and by OpenSSL.

The no-self-checks rows come from a separate interleaved run on the same machine. In that run, the hardened clever-pq builds re-measured within 0.1% of the times below on Zen 5 and 4–9% slower on M5, so the M5 no-self-checks speeds are conservative. Each cell shows speed vs OpenSSL 1 thread, then the median. † marks SPHINCS+ round 3.1 code, which has the same cost structure as FIPS 205 but is not byte-compatible.

### AMD EPYC 9B45 (Zen 5)

| Library | Fault-hardened | Sign 1T | Sign 8T (vs OpenSSL 1T) | Verify 1T | KeyGen 1T |
|---|:-:|---:|---:|---:|---:|
| **clever-pq Signer, no self-checks (benchmark-only)** |  | **9.66× · 11.58 ms** | **43.8× · 2.55 ms** | — | — |
| **clever-pq one-shot, no self-checks (benchmark-only)** |  | **7.25× · 15.43 ms** | — | — | — |
| rust-pq, top-tree cache |  | 5.46× · 20.47 ms | — | — | — |
| **clever-pq Signer** | ✓ | **4.83× · 23.18 ms** | **21.9× · 5.10 ms** | — | — |
| rust-pq |  | 4.77× · 23.47 ms | — | 3.20× · 35.3 µs | 4.82× · 3.02 ms |
| fastslhdsa Signer | ✓ | 4.69× · 23.82 ms | 20.8× · 5.39 ms | — | — |
| **clever-pq one-shot** | ✓ | **3.87× · 28.90 ms** | — | **4.17× · 27.1 µs** | **7.21× · 2.02 ms** |
| fastslhdsa one-shot | ✓ | 3.56× · 31.43 ms | — | 3.98× · 28.4 µs | 7.10× · 2.05 ms |
| Fluhrer parallel-sphincsplus |  | 2.30× · 48.56 ms | 13.0× · 8.60 ms | 1.38× · 81.6 µs | 2.27× · 6.42 ms |
| conduition, root-tree cache |  | 2.15× · 52.11 ms | — | — | — |
| conduition |  | 1.87× · 59.93 ms | — | 0.42× · 272 µs | 1.83× · 7.94 ms |
| SPHINCS+ sha2-avx2 † |  | 1.12× · 99.52 ms | — | 0.74× · 154 µs | 1.11× · 13.15 ms |
| OpenSSL |  | 1.00× · 111.9 ms | — | 1.00× · 113 µs | 1.00× · 14.55 ms |
| PQClean avx2 † |  | 0.89× · 125.1 ms | — | 0.55× · 206 µs | 0.87× · 16.77 ms |
| RustCrypto slh-dsa |  | 0.71× · 158.6 ms | — | 0.74× · 152 µs | 0.73× · 19.84 ms |
| fips205 |  | 0.54× · 208.7 ms | — | 0.54× · 208 µs | 0.54× · 27.01 ms |
| CIRCL |  | 0.44× · 252.0 ms | — | 0.47× · 242 µs | 0.44× · 33.09 ms |
| liboqs |  | 0.36× · 313.1 ms | — | 0.36× · 314 µs | 0.35× · 41.08 ms |
| slhdsa-c |  | 0.36× · 314.2 ms | — | 0.38× · 295 µs | 0.35× · 41.16 ms |
| rust-pq parallel, top-tree cache |  | — | 33.3× · 3.36 ms | — | — |
| rust-pq parallel |  | — | 28.0× · 3.99 ms | — | — |
| conduition multithread |  | — | 3.40× · 32.86 ms | — | — |

### Apple M5 Max

| Library | Fault-hardened | Sign 1T | Sign 16T (vs OpenSSL 1T) | Verify 1T | KeyGen 1T |
|---|:-:|---:|---:|---:|---:|
| **clever-pq Signer, no self-checks (benchmark-only)** |  | **2.51× · 23.24 ms** | **36.2× · 1.62 ms** | — | — |
| rust-pq, top-tree cache |  | 2.18× · 26.83 ms | — | — | — |
| fastslhdsa Signer, no self-checks (benchmark-only) |  | 2.17× · 26.95 ms | 31.6× · 1.85 ms | — | — |
| rust-pq |  | 1.88× · 31.01 ms | — | 1.87× · 31.6 µs | 1.84× · 4.14 ms |
| **clever-pq one-shot, no self-checks (benchmark-only)** |  | **1.82× · 32.12 ms** | — | — | — |
| fastslhdsa one-shot, no self-checks (benchmark-only) |  | 1.60× · 36.46 ms | — | — | — |
| PyCryptodome |  | 1.44× · 40.56 ms | — | 0.13× · 457 µs | 1.46× · 5.22 ms |
| **clever-pq Signer** | ✓ | **1.31× · 44.48 ms** | **18.9× · 3.09 ms** | — | — |
| RustCrypto slh-dsa |  | 1.10× · 53.27 ms | — | 1.09× · 54.2 µs | 1.08× · 7.04 ms |
| fastslhdsa Signer | ✓ | 1.07× · 54.70 ms | 16.1× · 3.64 ms | — | — |
| BoringSSL |  | 1.03× · 56.68 ms | — | 1.10× · 53.7 µs | 1.03× · 7.39 ms |
| **clever-pq one-shot** | ✓ | **1.01× · 57.62 ms** | — | **1.84× · 32.1 µs** | **1.93× · 3.96 ms** |
| OpenSSL |  | 1.00× · 58.45 ms | — | 1.00× · 59.1 µs | 1.00× · 7.62 ms |
| fastslhdsa one-shot | ✓ | 0.81× · 72.20 ms | — | 1.54× · 38.5 µs | 1.63× · 4.69 ms |
| wolfSSL |  | 0.76× · 77.36 ms | — | 0.78× · 76.2 µs | 0.74× · 10.29 ms |
| conduition, root-tree cache |  | 0.60× · 97.98 ms | — | — | — |
| Botan |  | 0.55× · 105.4 ms | — | 0.53× · 112 µs | 0.55× · 13.85 ms |
| CIRCL |  | 0.55× · 105.7 ms | — | 0.56× · 105 µs | 0.56× · 13.66 ms |
| conduition |  | 0.52× · 113.4 ms | — | 0.26× · 230 µs | 0.51× · 14.95 ms |
| slhdsa-c |  | 0.25× · 232.1 ms | — | 0.25× · 239 µs | 0.25× · 30.07 ms |
| liboqs |  | 0.25× · 235.3 ms | — | 0.25× · 237 µs | 0.25× · 30.75 ms |
| SPHINCS+ ref † |  | 0.21× · 283.5 ms | — | 0.21× · 278 µs | 0.21× · 36.93 ms |
| PQClean clean † |  | 0.20× · 291.9 ms | — | 0.20× · 294 µs | 0.20× · 39.04 ms |
| fips205 |  | 0.12× · 508.1 ms | — | 0.12× · 487 µs | 0.12× · 65.88 ms |
| rust-pq parallel |  | — | 26.9× · 2.17 ms | — | — |
| rust-pq parallel, top-tree cache |  | — | 25.3× · 2.31 ms | — | — |
| conduition multithread |  | — | 0.95× · 61.82 ms | — | — |

Structured results with min / p10 / p90, per-library build flags and cross-verification: [Zen 5 JSON](bench/results/slhdsa-compare-zen5.json) · [M5 Max JSON](bench/results/slhdsa-compare-m5.json) · [no-self-checks JSON](bench/results/slhdsa-unhardened-bench.json) (includes the exact patches).

## SLH-DSA: all 12 parameter sets, multi-thread Signer and WebAssembly

clever-pq vs fastslhdsa 0.1.0, both fault-hardened on every row. Settings: pure mode, empty context, deterministic signing, 64-byte messages, 5 paired alternating rounds, and byte-for-byte pre-verification before timing. Sign compares against fastslhdsa's prevalidated 1-thread signer, which is faster than its one-shot API. Ratio = fastslhdsa time ÷ clever-pq time.

| Target | Faster on | Range | Geomean |
|---|---:|---:|---:|
| Apple M5 Max | 36/36 | 1.15–1.64× | **1.33×** |
| AMD EPYC 9B45 (Zen 5) | 36/36 | 1.02–1.19× | **1.09×** |
| WebAssembly, direct emitter | 36/36 | 1.54–3.45× | **2.19×** |
| WebAssembly, LLVM SIMD128 | 36/36 | 1.54–2.54× | **1.95×** |

Absolute numbers differ slightly from the SHA2-128s comparison above, which uses hedged signing and 32-byte messages.

### Apple M5 Max

| Parameter set | KeyGen | Sign | Verify |
|---|---:|---:|---:|
| SLH-DSA-SHA2-128s | 3.89 ms vs 4.63 ms (**1.19×**) | 55.21 ms vs 65.37 ms (**1.18×**) | 33.3 µs vs 39.6 µs (**1.19×**) |
| SLH-DSA-SHA2-128f | 61.1 µs vs 72.3 µs (**1.18×**) | 3.01 ms vs 3.56 ms (**1.18×**) | 92.9 µs vs 114 µs (**1.23×**) |
| SLH-DSA-SHA2-192s | 5.84 ms vs 6.69 ms (**1.15×**) | 114.6 ms vs 145.8 ms (**1.27×**) | 60.7 µs vs 81.2 µs (**1.34×**) |
| SLH-DSA-SHA2-192f | 91.4 µs vs 106 µs (**1.15×**) | 5.40 ms vs 6.69 ms (**1.24×**) | 154 µs vs 194 µs (**1.26×**) |
| SLH-DSA-SHA2-256s | 3.87 ms vs 4.81 ms (**1.24×**) | 108.5 ms vs 148.2 ms (**1.37×**) | 87.7 µs vs 112 µs (**1.28×**) |
| SLH-DSA-SHA2-256f | 243 µs vs 284 µs (**1.17×**) | 10.78 ms vs 13.43 ms (**1.25×**) | 165 µs vs 209 µs (**1.27×**) |
| SLH-DSA-SHAKE-128s | 14.60 ms vs 21.22 ms (**1.45×**) | 212.7 ms vs 302.4 ms (**1.42×**) | 119 µs vs 191 µs (**1.60×**) |
| SLH-DSA-SHAKE-128f | 243 µs vs 336 µs (**1.38×**) | 12.01 ms vs 16.57 ms (**1.38×**) | 337 µs vs 553 µs (**1.64×**) |
| SLH-DSA-SHAKE-192s | 21.52 ms vs 29.76 ms (**1.38×**) | 380.5 ms vs 520.3 ms (**1.37×**) | 173 µs vs 269 µs (**1.55×**) |
| SLH-DSA-SHAKE-192f | 361 µs vs 470 µs (**1.30×**) | 19.30 ms vs 25.66 ms (**1.33×**) | 497 µs vs 788 µs (**1.58×**) |
| SLH-DSA-SHAKE-256s | 14.19 ms vs 19.95 ms (**1.41×**) | 343.3 ms vs 476.2 ms (**1.39×**) | 259 µs vs 408 µs (**1.57×**) |
| SLH-DSA-SHAKE-256f | 911 µs vs 1.26 ms (**1.39×**) | 37.53 ms vs 51.56 ms (**1.37×**) | 515 µs vs 818 µs (**1.59×**) |

### AMD EPYC 9B45 (Zen 5)

| Parameter set | KeyGen | Sign | Verify |
|---|---:|---:|---:|
| SLH-DSA-SHA2-128s | 2.01 ms vs 2.05 ms (**1.02×**) | 28.88 ms vs 29.73 ms (**1.03×**) | 27.4 µs vs 28.4 µs (**1.04×**) |
| SLH-DSA-SHA2-128f | 35.5 µs vs 38.0 µs (**1.07×**) | 1.73 ms vs 1.99 ms (**1.15×**) | 74.3 µs vs 78.6 µs (**1.06×**) |
| SLH-DSA-SHA2-192s | 3.02 ms vs 3.15 ms (**1.04×**) | 62.88 ms vs 67.34 ms (**1.07×**) | 58.6 µs vs 67.0 µs (**1.14×**) |
| SLH-DSA-SHA2-192f | 52.9 µs vs 57.7 µs (**1.09×**) | 3.07 ms vs 3.57 ms (**1.16×**) | 138 µs vs 150 µs (**1.09×**) |
| SLH-DSA-SHA2-256s | 2.02 ms vs 2.11 ms (**1.04×**) | 60.88 ms vs 70.55 ms (**1.16×**) | 80.6 µs vs 91.5 µs (**1.14×**) |
| SLH-DSA-SHA2-256f | 130 µs vs 142 µs (**1.09×**) | 5.99 ms vs 6.97 ms (**1.16×**) | 148 µs vs 164 µs (**1.11×**) |
| SLH-DSA-SHAKE-128s | 6.60 ms vs 7.23 ms (**1.10×**) | 94.54 ms vs 103.2 ms (**1.09×**) | 77.5 µs vs 88.7 µs (**1.14×**) |
| SLH-DSA-SHAKE-128f | 104 µs vs 113 µs (**1.09×**) | 5.21 ms vs 5.67 ms (**1.09×**) | 201 µs vs 239 µs (**1.19×**) |
| SLH-DSA-SHAKE-192s | 9.65 ms vs 10.58 ms (**1.10×**) | 167.8 ms vs 179.9 ms (**1.07×**) | 111 µs vs 122 µs (**1.10×**) |
| SLH-DSA-SHAKE-192f | 151 µs vs 166 µs (**1.09×**) | 8.36 ms vs 9.04 ms (**1.08×**) | 294 µs vs 333 µs (**1.13×**) |
| SLH-DSA-SHAKE-256s | 6.37 ms vs 6.78 ms (**1.07×**) | 151.0 ms vs 156.8 ms (**1.04×**) | 161 µs vs 178 µs (**1.10×**) |
| SLH-DSA-SHAKE-256f | 398 µs vs 425 µs (**1.07×**) | 16.49 ms vs 17.36 ms (**1.05×**) | 313 µs vs 350 µs (**1.12×**) |

<details>
<summary>Zen 5, same objects linked in the other order (36/36 faster, geomean 1.09×)</summary>

The same object files linked in the opposite order, to rule out code-placement effects.

| Parameter set | KeyGen | Sign | Verify |
|---|---:|---:|---:|
| SLH-DSA-SHA2-128s | 2.01 ms vs 2.05 ms (**1.02×**) | 28.90 ms vs 29.74 ms (**1.03×**) | 27.5 µs vs 28.4 µs (**1.03×**) |
| SLH-DSA-SHA2-128f | 35.6 µs vs 37.1 µs (**1.04×**) | 1.73 ms vs 1.94 ms (**1.12×**) | 74.4 µs vs 78.6 µs (**1.06×**) |
| SLH-DSA-SHA2-192s | 3.02 ms vs 3.16 ms (**1.04×**) | 62.40 ms vs 67.54 ms (**1.08×**) | 58.1 µs vs 66.8 µs (**1.15×**) |
| SLH-DSA-SHA2-192f | 53.0 µs vs 56.8 µs (**1.07×**) | 3.08 ms vs 3.60 ms (**1.17×**) | 138 µs vs 148 µs (**1.08×**) |
| SLH-DSA-SHA2-256s | 2.03 ms vs 2.11 ms (**1.04×**) | 60.95 ms vs 70.21 ms (**1.15×**) | 80.5 µs vs 91.8 µs (**1.14×**) |
| SLH-DSA-SHA2-256f | 130 µs vs 145 µs (**1.12×**) | 5.98 ms vs 6.96 ms (**1.16×**) | 148 µs vs 164 µs (**1.11×**) |
| SLH-DSA-SHAKE-128s | 6.60 ms vs 7.24 ms (**1.10×**) | 94.69 ms vs 103.2 ms (**1.09×**) | 77.4 µs vs 88.7 µs (**1.15×**) |
| SLH-DSA-SHAKE-128f | 104 µs vs 113 µs (**1.09×**) | 5.21 ms vs 5.68 ms (**1.09×**) | 201 µs vs 239 µs (**1.19×**) |
| SLH-DSA-SHAKE-192s | 9.65 ms vs 10.58 ms (**1.10×**) | 167.9 ms vs 179.9 ms (**1.07×**) | 111 µs vs 122 µs (**1.10×**) |
| SLH-DSA-SHAKE-192f | 151 µs vs 166 µs (**1.09×**) | 8.36 ms vs 9.04 ms (**1.08×**) | 294 µs vs 332 µs (**1.13×**) |
| SLH-DSA-SHAKE-256s | 6.37 ms vs 6.79 ms (**1.07×**) | 151.1 ms vs 156.8 ms (**1.04×**) | 161 µs vs 178 µs (**1.11×**) |
| SLH-DSA-SHAKE-256f | 398 µs vs 425 µs (**1.07×**) | 16.48 ms vs 17.36 ms (**1.05×**) | 313 µs vs 351 µs (**1.12×**) |

</details>

### Multi-thread Signer (Apple M5 Max)

`bindings/c/clever_pq_signer.c` vs the fastslhdsa signer across **144 configurations**: 12 sets × 1/4/8/16 threads × 0/1/2 cached layers, 20 paired rounds each, with a paired bootstrap 95% CI. clever-pq has a CI-confirmed win on **139**, a statistical tie on **5** and a loss on **0**. Its paired median is lower on 143 of 144. The ties are SHA2-128f 8T/L0, SHA2-128f 16T/L0, SHA2-128f 16T/L1, SHA2-128f 16T/L2 and SHA2-192f 16T/L0.

16-thread, 2-layer anchors, re-measured over 101 alternating rounds:

| Parameter set | Threads | clever-pq | fastslhdsa | Ratio | 95% CI |
|---|---:|---:|---:|---:|---|
| SHA2-128s | 16 | 3.079 ms | 3.613 ms | 1.180× | 1.154–1.194 |
| SHA2-128f | 16 | 0.285 ms | 0.322 ms | 1.139× | 0.996–1.302 |
| SHA2-192f | 16 | 0.487 ms | 0.527 ms | 1.088× | 1.026–1.162 |
| SHAKE-256s | 16 | 29.273 ms | 40.662 ms | 1.395× | 1.386–1.407 |

`SHA2-128f` at 16 threads (**0.285 vs 0.322 ms**) is faster on the median but a **tie** at 95% confidence: its CI (0.996–1.302) crosses 1.00.

<details>
<summary>All 12 sets at 2 cached layers (median of 20 paired rounds; ties marked)</summary>

| Parameter set | 1T | 4T | 8T | 16T |
|---|---:|---:|---:|---:|
| SHA2-128s | **63.593 vs 75.600 ms (1.20×)** | **14.821 vs 17.207 ms (1.15×)** | **8.361 vs 10.060 ms (1.20×)** | **4.911 vs 5.791 ms (1.18×)** |
| SHA2-128f | **4.544 vs 4.841 ms (1.08×)** | **1.008 vs 1.079 ms (1.07×)** | **0.529 vs 0.551 ms (1.05×)** | 0.390 vs 0.416 ms (1.06×), tie |
| SHA2-192s | **103.634 vs 131.995 ms (1.27×)** | **26.780 vs 34.066 ms (1.27×)** | **14.625 vs 18.576 ms (1.28×)** | **10.104 vs 13.111 ms (1.29×)** |
| SHA2-192f | **5.767 vs 6.696 ms (1.16×)** | **1.559 vs 1.733 ms (1.11×)** | **0.855 vs 0.917 ms (1.07×)** | **0.494 vs 0.546 ms (1.14×)** |
| SHA2-256s | **103.468 vs 141.560 ms (1.37×)** | **28.763 vs 39.048 ms (1.37×)** | **16.818 vs 22.122 ms (1.35×)** | **10.619 vs 14.431 ms (1.36×)** |
| SHA2-256f | **11.035 vs 13.173 ms (1.20×)** | **2.950 vs 3.416 ms (1.16×)** | **1.637 vs 1.869 ms (1.15×)** | **0.965 vs 1.043 ms (1.09×)** |
| SHAKE-128s | **180.033 vs 256.631 ms (1.42×)** | **49.747 vs 73.948 ms (1.49×)** | **39.292 vs 54.860 ms (1.40×)** | **25.925 vs 39.999 ms (1.52×)** |
| SHAKE-128f | **14.244 vs 16.488 ms (1.16×)** | **4.324 vs 4.823 ms (1.14×)** | **2.679 vs 3.212 ms (1.21×)** | **1.574 vs 2.190 ms (1.38×)** |
| SHAKE-192s | **341.450 vs 432.907 ms (1.27×)** | **93.011 vs 116.756 ms (1.26×)** | **52.972 vs 72.604 ms (1.37×)** | **31.360 vs 43.368 ms (1.38×)** |
| SHAKE-192f | **21.636 vs 24.226 ms (1.12×)** | **9.664 vs 10.413 ms (1.08×)** | **3.480 vs 3.951 ms (1.15×)** | **2.020 vs 2.422 ms (1.21×)** |
| SHAKE-256s | **325.013 vs 427.521 ms (1.31×)** | **85.799 vs 113.505 ms (1.30×)** | **51.085 vs 69.201 ms (1.35×)** | **29.211 vs 39.319 ms (1.34×)** |
| SHAKE-256f | **38.232 vs 48.349 ms (1.26×)** | **11.922 vs 13.413 ms (1.13×)** | **6.670 vs 7.820 ms (1.17×)** | **4.093 vs 4.628 ms (1.13×)** |

</details>

### WebAssembly (Node.js, Apple M5 Max)

clever-pq ships two Wasm builds: `clever_pq.wasm` from Clever's direct emitter, and `clever_pq.llvm.wasm` from LLVM with SIMD128. Both beat fastslhdsa on all 36 operations. For SLH-DSA the **direct build is faster than the LLVM build on 33 of 36** operations; the exceptions are SLH-DSA-SHAKE-256s Sign, SLH-DSA-SHAKE-256s Verify and SLH-DSA-SHAKE-256f Verify. Cells: direct / LLVM / fastslhdsa time, then fastslhdsa ÷ direct and fastslhdsa ÷ LLVM.

<details>
<summary>All 12 parameter sets in WebAssembly</summary>

| Parameter set | KeyGen (direct / LLVM / fastslhdsa) | Sign | Verify |
|---|---:|---:|---:|
| SLH-DSA-SHA2-128s | 14.69 ms / 20.02 ms / 50.83 ms (**3.45×** / 2.54×) | 213.9 ms / 286.3 ms / 720.1 ms (**3.39×** / 2.53×) | 149 µs / 177 µs / 393 µs (**2.64×** / 2.21×) |
| SLH-DSA-SHA2-128f | 228 µs / 315 µs / 785 µs (**3.44×** / 2.51×) | 11.47 ms / 15.37 ms / 38.12 ms (**3.33×** / 2.48×) | 398 µs / 480 µs / 1.10 ms (**2.75×** / 2.28×) |
| SLH-DSA-SHA2-192s | 23.62 ms / 30.48 ms / 73.52 ms (**3.12×** / 2.41×) | 474.9 ms / 558.5 ms / 1.26 s (**2.65×** / 2.26×) | 228 µs / 263 µs / 542 µs (**2.38×** / 2.06×) |
| SLH-DSA-SHA2-192f | 372 µs / 483 µs / 1.16 ms (**3.13×** / 2.42×) | 22.22 ms / 26.98 ms / 62.33 ms (**2.80×** / 2.31×) | 593 µs / 720 µs / 1.62 ms (**2.74×** / 2.25×) |
| SLH-DSA-SHA2-256s | 15.75 ms / 20.28 ms / 48.63 ms (**3.09×** / 2.40×) | 458.3 ms / 517.4 ms / 1.12 s (**2.45×** / 2.17×) | 326 µs / 382 µs / 819 µs (**2.51×** / 2.14×) |
| SLH-DSA-SHA2-256f | 984 µs / 1.27 ms / 3.05 ms (**3.08×** / 2.39×) | 44.78 ms / 53.66 ms / 123.6 ms (**2.75×** / 2.30×) | 617 µs / 739 µs / 1.66 ms (**2.69×** / 2.23×) |
| SLH-DSA-SHAKE-128s | 26.18 ms / 27.53 ms / 45.70 ms (**1.75×** / 1.66×) | 380.7 ms / 395.9 ms / 651.5 ms (**1.71×** / 1.65×) | 228 µs / 232 µs / 358 µs (**1.57×** / 1.55×) |
| SLH-DSA-SHAKE-128f | 409 µs / 432 µs / 713 µs (**1.74×** / 1.65×) | 20.27 ms / 21.10 ms / 34.61 ms (**1.71×** / 1.64×) | 621 µs / 635 µs / 1.00 ms (**1.61×** / 1.58×) |
| SLH-DSA-SHAKE-192s | 39.88 ms / 40.75 ms / 67.18 ms (**1.68×** / 1.65×) | 698.0 ms / 704.7 ms / 1.14 s (**1.64×** / 1.62×) | 327 µs / 328 µs / 506 µs (**1.54×** / 1.54×) |
| SLH-DSA-SHAKE-192f | 615 µs / 629 µs / 1.04 ms (**1.69×** / 1.65×) | 34.24 ms / 34.41 ms / 56.17 ms (**1.64×** / 1.63×) | 934 µs / 934 µs / 1.48 ms (**1.58×** / 1.58×) |
| SLH-DSA-SHAKE-256s | 26.38 ms / 26.99 ms / 45.99 ms (**1.74×** / 1.71×) | 637.1 ms / 634.7 ms / 1.05 s (**1.65×** / 1.66×) | 482 µs / 479 µs / 778 µs (**1.61×** / 1.62×) |
| SLH-DSA-SHAKE-256f | 1.63 ms / 1.67 ms / 2.85 ms (**1.74×** / 1.70×) | 68.22 ms / 69.32 ms / 116.1 ms (**1.70×** / 1.67×) | 937 µs / 933 µs / 1.52 ms (**1.62×** / 1.63×) |

</details>

## ML-KEM (FIPS 203) vs OpenSSL, liboqs, RustCrypto and libcrux

<img alt="ML-KEM and ML-DSA: geomean speedup vs OpenSSL for clever-pq, libcrux, liboqs and RustCrypto" src="docs/charts/mlkem-mldsa.png" width="920">

The chart is library to library: each bar is the geomean of OpenSSL time ÷ library time over every ML-KEM (6) or ML-DSA (9) operation, so OpenSSL is `1.00×`. The tables below use the other ratio, competitor time ÷ clever-pq time.

Median latency in µs over 15 paired rounds; competitor ÷ clever-pq ratio in brackets. On Zen 5, liboqs is marginally faster on ML-KEM-768 KeyGen (0.98×) and Encaps (0.99×). clever-pq is faster on every other ML-KEM and ML-DSA operation, on both machines.

### Apple M5 Max

| Operation (µs) | clever-pq | OpenSSL 4.1.0 | liboqs 0.16.0 | RustCrypto 0.3.4 | libcrux 0.0.11 |
|---|---:|---:|---:|---:|---:|
| ML-KEM-768 KeyGen | **4.87** | 23.50 (**4.82×**) | 10.08 (**2.07×**) | 25.32 (**5.20×**) | 9.64 (**1.98×**) |
| ML-KEM-768 Encaps | **5.36** | 15.07 (**2.81×**) | 11.97 (**2.23×**) | 26.48 (**4.94×**) | 7.82 (**1.46×**) |
| ML-KEM-768 Decaps | **6.22** | 24.22 (**3.90×**) | 13.50 (**2.17×**) | 36.19 (**5.82×**) | 8.40 (**1.35×**) |
| ML-KEM-1024 KeyGen | **7.72** | 35.05 (**4.54×**) | 15.27 (**1.98×**) | 37.96 (**4.91×**) | 14.12 (**1.83×**) |
| ML-KEM-1024 Encaps | **8.57** | 20.83 (**2.43×**) | 16.88 (**1.97×**) | 38.25 (**4.46×**) | 11.13 (**1.30×**) |
| ML-KEM-1024 Decaps | **9.51** | 30.89 (**3.25×**) | 19.10 (**2.01×**) | 48.45 (**5.09×**) | 11.54 (**1.21×**) |

### AMD EPYC 9B45 (Zen 5)

| Operation (µs) | clever-pq | OpenSSL 4.1.1 | liboqs 0.16.0 | RustCrypto 0.3.4 | libcrux 0.0.11 |
|---|---:|---:|---:|---:|---:|
| ML-KEM-768 KeyGen | **6.06** | 32.84 (**5.42×**) | 5.93 (0.98×) | 52.10 (**8.60×**) | 9.37 (**1.55×**) |
| ML-KEM-768 Encaps | **6.58** | 21.15 (**3.21×**) | 6.53 (0.99×) | 51.78 (**7.87×**) | 10.06 (**1.53×**) |
| ML-KEM-768 Decaps | **7.06** | 32.79 (**4.65×**) | 8.71 (**1.23×**) | 71.15 (**10.08×**) | 8.73 (**1.24×**) |
| ML-KEM-1024 KeyGen | **7.80** | 49.44 (**6.34×**) | 7.94 (**1.02×**) | 78.64 (**10.08×**) | 12.55 (**1.61×**) |
| ML-KEM-1024 Encaps | **8.74** | 28.78 (**3.29×**) | 8.88 (**1.02×**) | 75.86 (**8.68×**) | 13.69 (**1.57×**) |
| ML-KEM-1024 Decaps | **9.44** | 43.90 (**4.65×**) | 11.79 (**1.25×**) | 101.03 (**10.70×**) | 12.16 (**1.29×**) |

## ML-DSA (FIPS 204) vs OpenSSL, liboqs and RustCrypto

Median latency in µs over 15 paired rounds, signing 64 distinct messages in deterministic mode. All four implementations produce byte-identical signatures, so each does the same number of rejection-sampling iterations.

### Apple M5 Max

| Operation (µs) | clever-pq | OpenSSL 4.1.0 | liboqs 0.16.0 | RustCrypto 0.1.2 |
|---|---:|---:|---:|---:|
| ML-DSA-44 KeyGen | **11.27** | 37.79 (**3.35×**) | 22.90 (**2.03×**) | 78.40 (**6.95×**) |
| ML-DSA-44 Sign | **41.73** | 210.60 (**5.05×**) | 58.85 (**1.41×**) | 291.99 (**7.00×**) |
| ML-DSA-44 Verify | **11.82** | 39.25 (**3.32×**) | 22.12 (**1.87×**) | 51.52 (**4.36×**) |
| ML-DSA-65 KeyGen | **18.45** | 72.59 (**3.94×**) | 40.94 (**2.22×**) | 132.60 (**7.19×**) |
| ML-DSA-65 Sign | **62.89** | 329.99 (**5.25×**) | 92.20 (**1.47×**) | 464.16 (**7.38×**) |
| ML-DSA-65 Verify | **17.80** | 61.00 (**3.43×**) | 37.82 (**2.12×**) | 80.79 (**4.54×**) |
| ML-DSA-87 KeyGen | **29.33** | 99.11 (**3.38×**) | 72.41 (**2.47×**) | 187.08 (**6.38×**) |
| ML-DSA-87 Sign | **78.52** | 374.10 (**4.76×**) | 125.09 (**1.59×**) | 512.00 (**6.52×**) |
| ML-DSA-87 Verify | **30.82** | 100.70 (**3.27×**) | 69.04 (**2.24×**) | 135.16 (**4.39×**) |

### AMD EPYC 9B45 (Zen 5)

| Operation (µs) | clever-pq | OpenSSL 4.1.1 | liboqs 0.16.0 | RustCrypto 0.1.2 |
|---|---:|---:|---:|---:|
| ML-DSA-44 KeyGen | **10.86** | 26.11 (**2.40×**) | 11.36 (**1.05×**) | 161.84 (**14.90×**) |
| ML-DSA-44 Sign | **39.21** | 89.60 (**2.28×**) | 42.07 (**1.07×**) | 576.52 (**14.70×**) |
| ML-DSA-44 Verify | **12.27** | 18.85 (**1.54×**) | 13.02 (**1.06×**) | 112.49 (**9.17×**) |
| ML-DSA-65 KeyGen | **20.06** | 60.47 (**3.01×**) | 20.43 (**1.02×**) | 266.76 (**13.30×**) |
| ML-DSA-65 Sign | **62.58** | 140.74 (**2.25×**) | 67.13 (**1.07×**) | 899.45 (**14.37×**) |
| ML-DSA-65 Verify | **19.30** | 28.65 (**1.48×**) | 22.16 (**1.15×**) | 174.97 (**9.06×**) |
| ML-DSA-87 KeyGen | **28.72** | 60.83 (**2.12×**) | 30.09 (**1.05×**) | 381.06 (**13.27×**) |
| ML-DSA-87 Sign | **65.77** | 149.22 (**2.27×**) | 69.83 (**1.06×**) | 973.26 (**14.80×**) |
| ML-DSA-87 Verify | **29.47** | 45.33 (**1.54×**) | 31.82 (**1.08×**) | 277.12 (**9.40×**) |

## ML-KEM and ML-DSA vs rscrypto, with prepared keys

[rscrypto](https://github.com/loadingalias/rscrypto) 0.14.0 can use a key three ways. clever-pq 0.2.0 adds a **prepared-key API** that matches the fastest of them. A prepared key expands a key once and reuses the result across operations:

- ML-KEM: the matrix `Â`, `t̂` and `H(ek)`, and for decapsulation `ŝ` and `z`.
- ML-DSA: the matrix `Â`, `NTT(t1·2^d)` and `tr`, and for signing `NTT(s1)`, `NTT(s2)`, `NTT(t0)` and `K`.

Preparing a key also checks it: FIPS 203 §7.2 and §7.3 for ML-KEM, and for an ML-DSA secret key a recomputation of `t = A·s1 + s2` that must match its `t0` and `tr`.

Median latency in µs over 15 paired alternating rounds. Ratios are rscrypto time ÷ clever-pq time, so above `1.00×` means clever-pq is faster. The prepared columns compare like with like: rscrypto prepared ÷ clever-pq prepared.

- **rscrypto**: keys parsed from FIPS bytes on every call. rscrypto validates a key on import, which for an ML-DSA secret key recomputes the public key, so this column overstates its per-call cost.
- **rscrypto typed**: typed keys parsed once outside the timed loop. This is rscrypto's normal usage.
- **prepared**: each library's prepared keys, built once outside the timed loop. rscrypto's prepare times include allocating its key object; clever-pq writes into caller-owned buffers.

**Summary.**

| | Apple M5 Max | AMD EPYC 9B45 (Zen 5) |
|---|---:|---:|
| clever-pq vs rscrypto typed (15 ops, geomean) | **1.49×** (1.22–1.96×) | **1.76×** (1.35–2.59×) |
| clever-pq prepared vs rscrypto prepared (10 ops, geomean) | **1.38×** (1.17–1.79×) | **1.58×** (1.21–1.84×) |
| clever-pq vs OpenSSL, plain / prepared where available | 3.71× / 6.14× | 2.81× / 4.47× |
| rscrypto vs OpenSSL, typed / best mode | 2.48× / 4.00× | 1.60× / 2.50× |

- **clever-pq is faster in every row on both machines.** That covers both plain modes, prepared vs prepared, key preparation, and SLH-DSA.
- **Prepared output is byte-identical to plain output.** The harness checks this before timing on both machines. `tests/c/test_prepared.c` checks it on random keys (also run on Zen 5 with AVX-512). The Wasm gate checks it on the NIST ACVP vectors.
- **A key used only once should skip preparation.** For a fresh exchange, plain clever-pq is the fastest path.

### Apple M5 Max

Apple Clang 21, `-O3 -mcpu=native`, unpinned.

| Operation (µs) | clever-pq | rscrypto | rscrypto typed | **clever-pq prepared** | rscrypto prepared |
|---|---:|---:|---:|---:|---:|
| ML-KEM-768 KeyGen | **4.82** | 9.23 (**1.91×**) | — | — | — |
| ML-KEM-768 Encaps | **5.32** | 7.91 (**1.49×**) | 7.68 (**1.44×**) | **1.98** | 3.54 (**1.79×**) |
| ML-KEM-768 Decaps | **6.07** | 10.33 (**1.70×**) | 8.98 (**1.48×**) | **3.72** | 5.87 (**1.58×**) |
| ML-KEM-1024 KeyGen | **7.61** | 14.64 (**1.92×**) | — | — | — |
| ML-KEM-1024 Encaps | **8.35** | 11.92 (**1.43×**) | 11.58 (**1.39×**) | **2.74** | 4.88 (**1.78×**) |
| ML-KEM-1024 Decaps | **9.47** | 15.09 (**1.59×**) | 13.27 (**1.40×**) | **5.14** | 7.92 (**1.54×**) |
| ML-DSA-44 KeyGen | **11.23** | 22.05 (**1.96×**) | — | — | — |
| ML-DSA-44 Sign | **40.91** | 65.17 (**1.59×**) | 51.19 (**1.25×**) | **32.12** | 40.03 (**1.25×**) |
| ML-DSA-44 Verify | **11.84** | 14.62 (**1.23×**) | 14.54 (**1.23×**) | **4.51** | 5.62 (**1.25×**) |
| ML-DSA-65 KeyGen | **18.38** | 34.74 (**1.89×**) | — | — | — |
| ML-DSA-65 Sign | **61.58** | 100.94 (**1.64×**) | 77.45 (**1.26×**) | **47.93** | 58.02 (**1.21×**) |
| ML-DSA-65 Verify | **17.66** | 22.93 (**1.30×**) | 22.94 (**1.30×**) | **5.64** | 6.82 (**1.21×**) |
| ML-DSA-87 KeyGen | **29.23** | 54.20 (**1.85×**) | — | — | — |
| ML-DSA-87 Sign | **72.86** | 127.55 (**1.75×**) | 88.69 (**1.22×**) | **47.12** | 55.43 (**1.18×**) |
| ML-DSA-87 Verify | **29.02** | 37.55 (**1.29×**) | 37.54 (**1.29×**) | **7.76** | 9.09 (**1.17×**) |

Preparing a key, once per key:

| Prepare step (µs, once per key) | clever-pq | rscrypto |
|---|---:|---:|
| ML-KEM-768 encapsulation key | **3.46** | 4.26 (**1.23×**) |
| ML-KEM-768 decapsulation key | **4.79** | 5.45 (**1.14×**) |
| ML-KEM-1024 encapsulation key | **5.71** | 6.70 (**1.17×**) |
| ML-KEM-1024 decapsulation key | **7.49** | 8.16 (**1.09×**) |
| ML-DSA-44 public key | **7.97** | 8.55 (**1.07×**) |
| ML-DSA-44 secret key | **12.92** | 25.72 (**1.99×**) |
| ML-DSA-65 public key | **13.18** | 15.79 (**1.20×**) |
| ML-DSA-65 secret key | **19.96** | 43.31 (**2.17×**) |
| ML-DSA-87 public key | **23.34** | 27.34 (**1.17×**) |
| ML-DSA-87 secret key | **33.75** | 72.57 (**2.15×**) |

A fresh ephemeral exchange (keygen, receiver checks `ek`, encaps, decaps):

| Fresh key exchange (µs) | clever-pq | rscrypto | rscrypto prepared |
|---|---:|---:|---:|
| ML-KEM-768 | **16.35** | 29.92 (**1.83×**) | 24.64 (**1.51×**) |
| ML-KEM-1024 | **25.55** | 45.20 (**1.77×**) | 35.63 (**1.39×**) |

SLH-DSA, 9 rounds (rscrypto's SLH-DSA signer has no fault self-checks; clever-pq's rows are its shipped, fault-hardened signer):

| SLH-DSA (Apple M5 Max) | clever-pq | rscrypto |
|---|---:|---:|
| SHA2-128s KeyGen | **3.88 ms** | 7.69 ms (**1.98×**) |
| SHA2-128s Sign | **57.37 ms** | 60.69 ms (**1.06×**) |
| SHA2-128s Verify | **32.8 µs** | 60.7 µs (**1.85×**) |
| SHA2-128f KeyGen | **62.0 µs** | 123.8 µs (**2.00×**) |
| SHA2-128f Sign | 3.06 ms | 3.07 ms (tie) |
| SHA2-128f Verify | **92.9 µs** | 177.2 µs (**1.91×**) |

### AMD EPYC 9B45 (Zen 5)

Clang 23, `-O3 -march=native` (AVX-512), pinned to one core with `taskset`. OpenSSL 4.1.1 is the distribution package and liboqs 0.16.0 was built from source; rscrypto and the other Rust libraries use `-C target-cpu=native`.

| Operation (µs) | clever-pq | rscrypto | rscrypto typed | **clever-pq prepared** | rscrypto prepared |
|---|---:|---:|---:|---:|---:|
| ML-KEM-768 KeyGen | **5.97** | 13.25 (**2.22×**) | — | — | — |
| ML-KEM-768 Encaps | **6.54** | 8.90 (**1.36×**) | 8.82 (**1.35×**) | **2.21** | 3.33 (**1.51×**) |
| ML-KEM-768 Decaps | **7.15** | 12.45 (**1.74×**) | 10.31 (**1.44×**) | **4.86** | 6.47 (**1.33×**) |
| ML-KEM-1024 KeyGen | **7.78** | 20.14 (**2.59×**) | — | — | — |
| ML-KEM-1024 Encaps | **8.63** | 12.20 (**1.41×**) | 12.10 (**1.40×**) | **2.86** | 4.23 (**1.48×**) |
| ML-KEM-1024 Decaps | **9.54** | 16.32 (**1.71×**) | 13.37 (**1.40×**) | **6.57** | 7.97 (**1.21×**) |
| ML-DSA-44 KeyGen | **10.77** | 26.19 (**2.43×**) | — | — | — |
| ML-DSA-44 Sign | **39.16** | 85.80 (**2.19×**) | 69.81 (**1.78×**) | **32.55** | 59.92 (**1.84×**) |
| ML-DSA-44 Verify | **12.32** | 19.19 (**1.56×**) | 19.23 (**1.56×**) | **5.12** | 9.10 (**1.78×**) |
| ML-DSA-65 KeyGen | **19.95** | 41.66 (**2.09×**) | — | — | — |
| ML-DSA-65 Sign | **62.52** | 132.39 (**2.12×**) | 103.72 (**1.66×**) | **51.54** | 82.71 (**1.60×**) |
| ML-DSA-65 Verify | **19.25** | 30.27 (**1.57×**) | 30.22 (**1.57×**) | **6.19** | 10.77 (**1.74×**) |
| ML-DSA-87 KeyGen | **28.40** | 62.57 (**2.20×**) | — | — | — |
| ML-DSA-87 Sign | **66.63** | 155.14 (**2.33×**) | 109.05 (**1.64×**) | **45.89** | 76.59 (**1.67×**) |
| ML-DSA-87 Verify | **29.22** | 46.95 (**1.61×**) | 46.67 (**1.60×**) | **8.13** | 14.05 (**1.73×**) |

Preparing a key, once per key:

| Prepare step (µs, once per key) | clever-pq | rscrypto |
|---|---:|---:|
| ML-KEM-768 encapsulation key | **4.32** | 5.48 (**1.27×**) |
| ML-KEM-768 decapsulation key | **6.52** | 6.73 (**1.03×**) |
| ML-KEM-1024 encapsulation key | **5.71** | 7.94 (**1.39×**) |
| ML-KEM-1024 decapsulation key | **8.64** | 9.39 (**1.09×**) |
| ML-DSA-44 public key | **7.49** | 9.93 (**1.33×**) |
| ML-DSA-44 secret key | **11.32** | 28.99 (**2.56×**) |
| ML-DSA-65 public key | **13.68** | 17.85 (**1.30×**) |
| ML-DSA-65 secret key | **19.19** | 48.97 (**2.55×**) |
| ML-DSA-87 public key | **23.08** | 29.19 (**1.26×**) |
| ML-DSA-87 secret key | **30.50** | 79.72 (**2.61×**) |

A fresh ephemeral exchange (keygen, receiver checks `ek`, encaps, decaps):

| Fresh key exchange (µs) | clever-pq | rscrypto | rscrypto prepared |
|---|---:|---:|---:|
| ML-KEM-768 | **19.85** | 36.00 (**1.81×**) | 30.02 (**1.51×**) |
| ML-KEM-1024 | **26.31** | 54.06 (**2.05×**) | 42.17 (**1.60×**) |

SLH-DSA, 9 rounds (rscrypto's SLH-DSA signer has no fault self-checks; clever-pq's rows are its shipped, fault-hardened signer):

| SLH-DSA (Zen 5) | clever-pq | rscrypto |
|---|---:|---:|
| SHA2-128s KeyGen | **2.01 ms** | 15.05 ms (**7.47×**) |
| SHA2-128s Sign | **28.99 ms** | 114.30 ms (**3.94×**) |
| SHA2-128s Verify | **27.1 µs** | 116.6 µs (**4.30×**) |
| SHA2-128f KeyGen | **35.6 µs** | 235.2 µs (**6.61×**) |
| SHA2-128f Sign | **1.73 ms** | 5.83 ms (**3.37×**) |
| SHA2-128f Verify | **75.7 µs** | 342.8 µs (**4.53×**) |

Harness and build: [`bench/rscrypto/`](bench/rscrypto/).

## WebAssembly

Node.js v24.14.1 (`--no-maglev`), Apple M5 Max. For ML-KEM and ML-DSA the **LLVM SIMD128 build is faster** on 15 of 15 operations (1.86× geomean). For SLH-DSA the direct emitter is faster on 33 of 36 ([above](#webassembly-nodejs-apple-m5-max)). The JavaScript binding loads `clever_pq.llvm.wasm` by default.

| Suite | Wasm direct vs fastslhdsa | Wasm LLVM vs fastslhdsa |
|---|---:|---:|
| SLH-DSA, 12 sets × 3 ops (geomean) | **2.19×** | **1.95×** |

| Operation | Wasm direct | Wasm LLVM SIMD128 |
|---|---:|---:|
| ML-KEM-768 KeyGen | 40.8 µs | 17.7 µs |
| ML-KEM-768 Encaps | 42.2 µs | 18.1 µs |
| ML-KEM-768 Decaps | 52.6 µs | 23.5 µs |
| ML-KEM-1024 KeyGen | 63.8 µs | 29.3 µs |
| ML-KEM-1024 Encaps | 63.4 µs | 29.5 µs |
| ML-KEM-1024 Decaps | 72.3 µs | 31.1 µs |
| ML-DSA-44 KeyGen | 37.3 µs | 28.1 µs |
| ML-DSA-44 Sign | 196.6 µs | 127.1 µs |
| ML-DSA-44 Verify | 38.5 µs | 28.5 µs |
| ML-DSA-65 KeyGen | 86.9 µs | 40.6 µs |
| ML-DSA-65 Sign | 466.5 µs | 299.9 µs |
| ML-DSA-65 Verify | 68.4 µs | 36.7 µs |
| ML-DSA-87 KeyGen | 102.4 µs | 62.0 µs |
| ML-DSA-87 Sign | 335.0 µs | 198.3 µs |
| ML-DSA-87 Verify | 106.9 µs | 61.9 µs |

## Methodology and raw logs

<details>
<summary>Hardware, build flags, harness and caveats</summary>

**Hardware and compilers**

- **Apple M5 Max** (6 Super + 12 Performance cores, macOS 27.3): Apple Clang 21, `-O3 -mcpu=native`. macOS has no CPU pinning, so 1-thread runs are unpinned. OpenSSL 4.1.0 and liboqs 0.16.0 are Homebrew prebuilt bottles, not built with `-mcpu=native`.
- **AMD EPYC 9B45 Zen 5** (4 cores × 2 SMT, Arch Linux): Clang 23.1.5, `-O3 -march=native`. 1-thread runs are pinned with `taskset`; the 8-thread runs use all 8 logical CPUs. OpenSSL 4.1.1 is the distribution package; liboqs 0.16.0 was built from source with x86-64 dispatch.
- **Rust competitors** (RustCrypto `ml-kem 0.3.4`, `ml-dsa 0.1.2`, `slh-dsa`; `libcrux-ml-kem 0.0.11`; rust-pq; conduition; fips205): `--release` with `-C target-cpu=native`. Per-library flags for the SLH-DSA comparison are in the JSON files.
- **WebAssembly:** Node.js v24.14.1 with `--no-maglev` (TurboFan only).

**Harness**

- **ML-KEM / ML-DSA:** 15 paired alternating rounds, median reported. Before timing, ML-KEM keys, ciphertexts and shared secrets are checked byte-for-byte against liboqs, RustCrypto and libcrux, and OpenSSL decapsulates clever-pq ciphertexts. ML-DSA signs 64 distinct 64-byte messages deterministically, and all 64 signatures are checked byte-identical across implementations. Every Verify call checks its result.
- **SLH-DSA, 12 sets:** 5 paired alternating rounds of about 100 ms per measurement, deterministic signing, 64-byte messages, byte-for-byte pre-verification, accept and reject checks. Ratios are ratios of medians.
- **SLH-DSA vs all libraries:** 3 interleaved rounds (15 KeyGen / 45 Sign / 600 Verify samples), pooled medians, hedged signing wherever the library supports it. Every driver checks its signatures and that a flipped bit is rejected, and each measured configuration was cross-verified by clever-pq and OpenSSL.
- **No-self-checks (benchmark-only) build:** a temporary patched copy of `src/` and of the Signer, built outside the repository with the same compiler and flags. It removes the redundant root computation, the PK.root comparison and the final self-verify. The patches and source hashes are in [`slhdsa-unhardened-bench.json`](bench/results/slhdsa-unhardened-bench.json). Every signature it produced was dumped and checked against the unmodified hardened clever-pq and OpenSSL, including byte-identity with a hardened re-sign using the same randomness.
- **Multi-thread Signer:** 20 paired rounds per configuration over 4 verified messages, with a paired percentile bootstrap 95% CI. Win = CI above 1, loss = CI below 1, otherwise tie.

**Caveats**

- OpenSSL ML-KEM / ML-DSA operations use pre-parsed `EVP_PKEY` handles built outside the timed loop. The other libraries parse raw FIPS 203/204 keys on every call, so this favors OpenSSL.
- OpenSSL KeyGen draws its seed from OpenSSL's CSPRNG. The other libraries take caller-supplied seeds.
- On M5, the conduition multithread signer spawns its own threads with no limit (up to 18 logical CPUs), and rust-pq is capped at 16 threads by a benchmark-only patch.
- The Zen 5 SLH-DSA comparison uses the prebuilt fastslhdsa `12003f0` library, so fastslhdsa's no-self-checks build was measured on M5 only.

</details>

<details>
<summary>Raw logs</summary>

| Benchmark | Apple M5 Max | AMD EPYC Zen 5 | WebAssembly |
|---|---|---|---|
| SLH-DSA-SHA2-128s vs all libraries | [JSON](bench/results/slhdsa-compare-m5.json) · [table](bench/results/slhdsa-compare-m5.md) · [samples](bench/results/slhdsa-compare-m5.raw.jsonl) | [JSON](bench/results/slhdsa-compare-zen5.json) · [table](bench/results/slhdsa-compare-zen5.md) · [samples](bench/results/slhdsa-compare-zen5.raw.jsonl) | — |
| SLH-DSA-SHA2-128s, no self-checks (benchmark-only) | [JSON](bench/results/slhdsa-unhardened-bench.json) | same file | — |
| SLH-DSA, 12 sets vs fastslhdsa | [log](bench/results/slhdsa-m5-w4-5r.txt) | [log](bench/results/slhdsa-zen5-w6-5r.txt) | [log](bench/results/slhdsa-wasm-w4-5r.txt) |
| SLH-DSA multi-thread Signer | [log](bench/results/slhdsa-m5-parallel-w4.txt) | — | — |
| ML-KEM and ML-DSA | [log](bench/results/native-m5-15r.txt) | [log](bench/results/native-zen5-15r.txt) | [log](bench/results/wasm-r3-11r.txt) |
| ML-KEM and ML-DSA vs rscrypto, prepared keys | [log](bench/results/rscrypto-prepared-m5-15r.txt) | [log](bench/results/rscrypto-prepared-zen5-15r.txt) | — |
| SLH-DSA vs rscrypto | [log](bench/results/rscrypto-slhdsa-m5-9r.txt) | [log](bench/results/rscrypto-slhdsa-zen5-9r.txt) | — |

Regenerate the charts and print every table on this page with `python3 tools/gen_charts.py --md`.

</details>
