# SLH-DSA-SHA2-128s vs all major implementations — Apple M5 Max

Raw samples: `slhdsa-compare-m5.raw.jsonl`; structured results and full method: `slhdsa-compare-m5.json`.
Medians over 3 interleaved rounds (1T: 15 keygen / 45 sign / 600 verify samples; 16T: 45 sign samples). Ratio = library / clever-pq (>1.00× = clever-pq faster). H = fault-hardened signing.

## KeyGen (1T)

| Library | H | Median | Min | p90 | vs clever-pq |
|---|:-:|---:|---:|---:|---:|
| clever-pq | ✓ | 3.96 ms | 3.82 ms | 4.17 ms | 1.00× |
| rust-pq |  | 4.14 ms | 3.98 ms | 4.39 ms | 1.05× |
| fastslhdsa | ✓ | 4.69 ms | 4.52 ms | 4.84 ms | 1.19× |
| PyCryptodome |  | 5.22 ms | 5.00 ms | 5.29 ms | 1.32× |
| RustCrypto slh-dsa |  | 7.04 ms | 6.92 ms | 7.29 ms | 1.78× |
| BoringSSL |  | 7.39 ms | 7.09 ms | 7.61 ms | 1.87× |
| OpenSSL |  | 7.62 ms | 7.37 ms | 7.75 ms | 1.93× |
| wolfSSL |  | 10.29 ms | 9.85 ms | 10.51 ms | 2.60× |
| CIRCL |  | 13.66 ms | 13.45 ms | 13.88 ms | 3.45× |
| Botan |  | 13.85 ms | 13.49 ms | 14.05 ms | 3.50× |
| conduition slh-experiments |  | 14.95 ms | 14.81 ms | 15.05 ms | 3.78× |
| slhdsa-c |  | 30.07 ms | 29.80 ms | 30.70 ms | 7.60× |
| liboqs |  | 30.75 ms | 30.08 ms | 31.00 ms | 7.77× |
| SPHINCS+ ref (sha2-128s simple) † |  | 36.93 ms | 36.42 ms | 37.58 ms | 9.34× |
| PQClean clean (sphincs-sha2-128s-simple) † |  | 39.04 ms | 38.42 ms | 39.67 ms | 9.87× |
| fips205 |  | 65.88 ms | 64.59 ms | 66.41 ms | 16.66× |

## Sign (1T)

| Library | H | Median | Min | p90 | vs clever-pq | vs clever-pq one-shot |
|---|:-:|---:|---:|---:|---:|---:|
| rust-pq (top-tree cache) |  | 26.83 ms | 26.18 ms | 27.52 ms | 0.60× | 0.47× |
| fastslhdsa Signer without self-checks (benchmark-only build) |  | 26.95 ms | 26.43 ms | 27.48 ms | 0.61× | 0.47× |
| rust-pq |  | 31.01 ms | 30.16 ms | 31.75 ms | 0.70× | 0.54× |
| fastslhdsa without self-checks (benchmark-only build) |  | 36.46 ms | 35.46 ms | 36.85 ms | 0.82× | 0.63× |
| PyCryptodome |  | 40.56 ms | 38.89 ms | 41.07 ms | 0.91× | 0.70× |
| clever-pq Signer (2 cached layers) | ✓ | 44.48 ms | 43.70 ms | 45.91 ms | 1.00× | 0.77× |
| RustCrypto slh-dsa |  | 53.27 ms | 52.60 ms | 54.90 ms | 1.20× | 0.93× |
| fastslhdsa Signer (2 cached layers) | ✓ | 54.70 ms | 53.98 ms | 55.21 ms | 1.23× | 0.95× |
| BoringSSL |  | 56.68 ms | 54.16 ms | 58.92 ms | 1.27× | 0.98× |
| clever-pq | ✓ | 57.62 ms | 55.68 ms | 60.13 ms | 1.29× | 1.00× |
| OpenSSL |  | 58.45 ms | 57.19 ms | 59.51 ms | 1.31× | 1.01× |
| fastslhdsa | ✓ | 72.20 ms | 70.91 ms | 74.05 ms | 1.62× | 1.25× |
| wolfSSL |  | 77.36 ms | 74.97 ms | 78.98 ms | 1.74× | 1.34× |
| conduition slh-experiments (root-tree cache) |  | 97.98 ms | 96.27 ms | 98.71 ms | 2.20× | 1.70× |
| Botan |  | 105.4 ms | 103.1 ms | 105.9 ms | 2.37× | 1.83× |
| CIRCL |  | 105.7 ms | 103.6 ms | 115.6 ms | 2.38× | 1.83× |
| conduition slh-experiments |  | 113.4 ms | 112.6 ms | 115.3 ms | 2.55× | 1.97× |
| slhdsa-c |  | 232.1 ms | 227.5 ms | 246.5 ms | 5.22× | 4.03× |
| liboqs |  | 235.3 ms | 230.4 ms | 239.4 ms | 5.29× | 4.08× |
| SPHINCS+ ref (sha2-128s simple) † |  | 283.5 ms | 279.0 ms | 286.3 ms | 6.37× | 4.92× |
| PQClean clean (sphincs-sha2-128s-simple) † |  | 291.9 ms | 289.3 ms | 296.3 ms | 6.56× | 5.07× |
| fips205 |  | 508.1 ms | 495.2 ms | 519.2 ms | 11.42× | 8.82× |

## Verify (1T)

| Library | H | Median | Min | p90 | vs clever-pq |
|---|:-:|---:|---:|---:|---:|
| rust-pq |  | 31.6 µs | 30.0 µs | 35.7 µs | 0.98× |
| clever-pq | ✓ | 32.1 µs | 30.9 µs | 36.2 µs | 1.00× |
| fastslhdsa | ✓ | 38.5 µs | 35.6 µs | 41.8 µs | 1.20× |
| BoringSSL |  | 53.7 µs | 49.3 µs | 56.8 µs | 1.67× |
| RustCrypto slh-dsa |  | 54.2 µs | 50.6 µs | 59.1 µs | 1.69× |
| OpenSSL |  | 59.1 µs | 55.7 µs | 62.6 µs | 1.84× |
| wolfSSL |  | 76.2 µs | 70.0 µs | 79.8 µs | 2.38× |
| CIRCL |  | 104.7 µs | 93.4 µs | 114.0 µs | 3.27× |
| Botan |  | 111.5 µs | 99.1 µs | 118.1 µs | 3.48× |
| conduition slh-experiments |  | 230.2 µs | 206.6 µs | 243.5 µs | 7.18× |
| liboqs |  | 236.7 µs | 208.6 µs | 249.1 µs | 7.38× |
| slhdsa-c |  | 239.4 µs | 221.1 µs | 255.9 µs | 7.47× |
| SPHINCS+ ref (sha2-128s simple) † |  | 278.2 µs | 254.3 µs | 299.0 µs | 8.68× |
| PQClean clean (sphincs-sha2-128s-simple) † |  | 294.2 µs | 267.3 µs | 307.0 µs | 9.18× |
| PyCryptodome |  | 457.0 µs | 422.3 µs | 489.9 µs | 14.25× |
| fips205 |  | 486.8 µs | 434.5 µs | 519.9 µs | 15.18× |

## Sign (16T)

| Library | H | Median | Min | p90 | vs clever-pq |
|---|:-:|---:|---:|---:|---:|
| fastslhdsa Signer without self-checks (benchmark-only build) |  | 1.85 ms | 1.82 ms | 2.01 ms | 0.60× |
| rust-pq parallel |  | 2.17 ms | 2.08 ms | 2.39 ms | 0.70× |
| rust-pq parallel (top-tree cache) |  | 2.31 ms | 2.23 ms | 2.78 ms | 0.75× |
| clever-pq Signer (2 cached layers) | ✓ | 3.09 ms | 3.03 ms | 3.24 ms | 1.00× |
| fastslhdsa Signer (2 cached layers) | ✓ | 3.64 ms | 3.55 ms | 3.73 ms | 1.18× |
| conduition slh-experiments multithread (own threads, uncapped: up to 18 logical CPUs) |  | 61.82 ms | 61.18 ms | 62.88 ms | 20.00× |

† SPHINCS+ round 3.1 (same cost structure as FIPS 205, not byte-compatible; FIPS 205 verifiers reject its signatures as expected).

## Cross-verification (one signature per measured configuration, except the fastslhdsa benchmark-only unhardened build which has no dump hook; verified by clever-pq and OpenSSL; flipped bit rejected by both)

- `boringssl`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `botan`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `circl`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `clever-pq`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `clever-pq-sign-entrypoint`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `clever-pq-signer-16T`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `clever-pq-signer-1T`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `conduition`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `conduition-cached`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `conduition-multithread`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `fastslhdsa`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `fastslhdsa-signer-16T`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `fips205`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `liboqs`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `openssl`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `pqclean-clean`: clever-pq:FAIL openssl:FAIL tamper-rejected:yes/yes FAIL -- EXPECTED: SPHINCS+ round 3.1 signature (no FIPS 205 context / domain-separated message encoding); FIPS 205 verifiers correctly reject it; it verifies under its own round-3.1 verifier (verify_ok in every run)
- `pycryptodome`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `rust-pq`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `rust-pq-cached`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `rust-pq-parallel-16T`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `rust-pq-parallel-cached-16T`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `rustcrypto`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `slhdsa-c`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `sphincsplus-ref`: clever-pq:FAIL openssl:FAIL tamper-rejected:yes/yes FAIL -- EXPECTED: SPHINCS+ round 3.1 signature (no FIPS 205 context / domain-separated message encoding); FIPS 205 verifiers correctly reject it; it verifies under its own round-3.1 verifier (verify_ok in every run)
- `wolfssl`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS

## Load

- single before: 7:59  up 2 days, 14:22, 5 users, load averages: 6.18 5.23 4.94 — top: WindowServer 40.9%; Antigravity Helper 28.7%; Google Chrome Helper (Aperitif Renderer) 20.7%; Google Chrome Helper (Aperitif) 19.0%; Claude Helper (Renderer) 15.2%
- single after: 8:02  up 2 days, 14:25, 6 users, load averages: 4.98 5.09 4.93 — top: WindowServer 48.2%; Google Chrome Helper (Aperitif Renderer) 18.8%; Google Chrome Helper (Aperitif) 16.5%; Codex (Aperitif) 12.7%; Antigravity Helper 12.2%
- multi before: 8:02  up 2 days, 14:25, 6 users, load averages: 4.82 5.05 4.92 — top: WindowServer 48.2%; Google Chrome Helper (Aperitif Renderer) 18.8%; Google Chrome Helper (Aperitif) 16.5%; Codex (Aperitif) 12.7%; Antigravity Helper 12.2%
- multi after: 8:03  up 2 days, 14:25, 6 users, load averages: 6.03 5.30 5.01 — top: WindowServer 44.6%; Codex (Aperitif) 38.3%; Google Chrome Helper (Aperitif Renderer) 16.8%; Google Chrome Helper (Aperitif) 14.5%; Codex (Aperitif Renderer) 10.9%

## Deviations from the reference harness

- C harness clock: CLOCK_MONOTONIC_RAW instead of CLOCK_MONOTONIC (1 us resolution on macOS)
- No CPU pinning on macOS (no taskset); 1T unpinned, 16T by thread count
- rust-pq: benchmark-only patch to rust/src/pool.rs available_threads() reading BENCH_AVAILABLE_THREADS=16 (the macOS stand-in for taskset -c <16 CPUs>)
- Randomness: getentropy(2) instead of Linux getrandom(2) in the slhdsa-c driver and the Rust drivers' common.rs
- liboqs driver: OQS_SIG_new(OQS_SIG_alg_slh_dsa_pure_sha2_128s) because the Homebrew dylib does not export OQS_SIG_slh_dsa_pure_sha2_128s_new
- OpenSSL 4.1.0 and liboqs 0.16.0 are Homebrew prebuilt bottles, not built from source with -mcpu=native
- wolfSSL built by hand (user_settings.h) because autotools is not installed and its CMake cannot enable ARMv8 SHA-256 asm
- Botan module sha2_32_armv8 instead of sha2_32_x86/avx2
- x86-only entries (PQClean avx2, SPHINCS+ sha2-avx2, Fluhrer AVX-512) are not applicable on arm64; PQClean clean and SPHINCS+ ref are used instead
- Optional DUMP_FILE hook added to every driver (outside timing) for cross-verification
