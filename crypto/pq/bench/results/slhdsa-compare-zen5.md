# SLH-DSA-SHA2-128s vs all major implementations — AMD EPYC 9B45 (Zen 5)

Raw samples: `slhdsa-compare-zen5.raw.jsonl`; structured results and full method: `slhdsa-compare-zen5.json`.
Medians over 3 interleaved rounds (1T: 15 keygen / 45 sign / 600 verify samples; 8T: 45 sign samples). Ratio = library / clever-pq (>1.00× = clever-pq faster). H = fault-hardened signing.

## KeyGen (1T)

| Library | H | Median | Min | p90 | vs clever-pq |
|---|:-:|---:|---:|---:|---:|
| clever-pq | ✓ | 2.02 ms | 2.01 ms | 2.02 ms | 1.00× |
| fastslhdsa | ✓ | 2.05 ms | 2.04 ms | 2.06 ms | 1.01× |
| rust-pq |  | 3.02 ms | 3.02 ms | 3.03 ms | 1.50× |
| Fluhrer parallel-sphincsplus |  | 6.42 ms | 6.31 ms | 6.53 ms | 3.18× |
| conduition slh-experiments |  | 7.94 ms | 7.93 ms | 7.95 ms | 3.94× |
| SPHINCS+ sha2-avx2 (sha2-128s simple) † |  | 13.15 ms | 13.13 ms | 13.35 ms | 6.52× |
| OpenSSL |  | 14.55 ms | 14.52 ms | 14.72 ms | 7.21× |
| PQClean avx2 (sphincs-sha2-128s-simple) † |  | 16.77 ms | 16.48 ms | 16.84 ms | 8.31× |
| RustCrypto slh-dsa |  | 19.84 ms | 19.73 ms | 23.86 ms | 9.83× |
| fips205 |  | 27.01 ms | 26.99 ms | 27.05 ms | 13.39× |
| CIRCL |  | 33.09 ms | 33.07 ms | 33.13 ms | 16.41× |
| liboqs |  | 41.08 ms | 40.99 ms | 41.16 ms | 20.36× |
| slhdsa-c |  | 41.16 ms | 41.12 ms | 41.28 ms | 20.41× |

## Sign (1T)

| Library | H | Median | Min | p90 | vs clever-pq | vs clever-pq one-shot |
|---|:-:|---:|---:|---:|---:|---:|
| rust-pq (top-tree cache) |  | 20.47 ms | 20.45 ms | 20.50 ms | 0.88× | 0.71× |
| clever-pq Signer (2 cached layers) | ✓ | 23.18 ms | 23.12 ms | 23.22 ms | 1.00× | 0.80× |
| rust-pq |  | 23.47 ms | 23.44 ms | 23.51 ms | 1.01× | 0.81× |
| fastslhdsa Signer (2 cached layers) | ✓ | 23.82 ms | 23.76 ms | 23.93 ms | 1.03× | 0.82× |
| clever-pq | ✓ | 28.90 ms | 28.87 ms | 28.98 ms | 1.25× | 1.00× |
| fastslhdsa | ✓ | 31.43 ms | 31.39 ms | 31.65 ms | 1.36× | 1.09× |
| Fluhrer parallel-sphincsplus |  | 48.56 ms | 48.03 ms | 49.83 ms | 2.10× | 1.68× |
| conduition slh-experiments (root-tree cache) |  | 52.11 ms | 52.06 ms | 52.25 ms | 2.25× | 1.80× |
| conduition slh-experiments |  | 59.93 ms | 59.90 ms | 60.02 ms | 2.59× | 2.07× |
| SPHINCS+ sha2-avx2 (sha2-128s simple) † |  | 99.52 ms | 99.37 ms | 99.73 ms | 4.29× | 3.44× |
| OpenSSL |  | 111.9 ms | 111.4 ms | 112.4 ms | 4.83× | 3.87× |
| PQClean avx2 (sphincs-sha2-128s-simple) † |  | 125.1 ms | 123.4 ms | 127.1 ms | 5.40× | 4.33× |
| RustCrypto slh-dsa |  | 158.6 ms | 143.6 ms | 158.8 ms | 6.84× | 5.49× |
| fips205 |  | 208.7 ms | 208.6 ms | 210.1 ms | 9.00× | 7.22× |
| CIRCL |  | 252.0 ms | 251.8 ms | 252.3 ms | 10.87× | 8.72× |
| liboqs |  | 313.1 ms | 312.1 ms | 314.0 ms | 13.51× | 10.83× |
| slhdsa-c |  | 314.2 ms | 313.7 ms | 314.8 ms | 13.55× | 10.87× |

## Verify (1T)

| Library | H | Median | Min | p90 | vs clever-pq |
|---|:-:|---:|---:|---:|---:|
| clever-pq | ✓ | 27.1 µs | 26.2 µs | 27.2 µs | 1.00× |
| fastslhdsa | ✓ | 28.4 µs | 27.3 µs | 28.6 µs | 1.05× |
| rust-pq |  | 35.3 µs | 34.1 µs | 36.0 µs | 1.30× |
| Fluhrer parallel-sphincsplus |  | 81.6 µs | 77.3 µs | 83.0 µs | 3.01× |
| OpenSSL |  | 112.9 µs | 112.6 µs | 117.1 µs | 4.17× |
| RustCrypto slh-dsa |  | 151.8 µs | 146.5 µs | 158.3 µs | 5.60× |
| SPHINCS+ sha2-avx2 (sha2-128s simple) † |  | 153.5 µs | 145.8 µs | 157.7 µs | 5.66× |
| PQClean avx2 (sphincs-sha2-128s-simple) † |  | 206.4 µs | 200.7 µs | 211.0 µs | 7.61× |
| fips205 |  | 207.7 µs | 204.7 µs | 211.9 µs | 7.66× |
| CIRCL |  | 242.4 µs | 237.4 µs | 266.4 µs | 8.94× |
| conduition slh-experiments |  | 271.8 µs | 267.3 µs | 292.1 µs | 10.03× |
| slhdsa-c |  | 294.9 µs | 290.3 µs | 306.9 µs | 10.88× |
| liboqs |  | 313.6 µs | 290.7 µs | 318.3 µs | 11.57× |

## Sign (8T)

| Library | H | Median | Min | p90 | vs clever-pq |
|---|:-:|---:|---:|---:|---:|
| rust-pq parallel (top-tree cache) |  | 3.36 ms | 3.34 ms | 3.76 ms | 0.66× |
| rust-pq parallel |  | 3.99 ms | 3.98 ms | 4.24 ms | 0.78× |
| clever-pq Signer (2 cached layers) | ✓ | 5.10 ms | 5.07 ms | 5.18 ms | 1.00× |
| fastslhdsa Signer (2 cached layers) | ✓ | 5.39 ms | 5.38 ms | 5.41 ms | 1.06× |
| Fluhrer parallel-sphincsplus |  | 8.60 ms | 8.40 ms | 8.73 ms | 1.69× |
| conduition slh-experiments multithread |  | 32.86 ms | 32.78 ms | 32.98 ms | 6.44× |

† SPHINCS+ round 3.1 (same cost structure as FIPS 205, not byte-compatible; FIPS 205 verifiers reject its signatures as expected).

## Cross-verification (one signature per measured configuration, except the fastslhdsa benchmark-only unhardened build which has no dump hook; verified by clever-pq and OpenSSL; flipped bit rejected by both)

- `circl`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `clever-pq`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `clever-pq-sign-entrypoint`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `clever-pq-signer-1T`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `clever-pq-signer-8T`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `conduition`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `conduition-cached`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `conduition-multithread`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `fastslhdsa`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `fastslhdsa-signer-8T`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `fips205`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `fluhrer-1T`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `fluhrer-8T`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `liboqs`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `openssl`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `pqclean-avx2`: clever-pq:FAIL openssl:FAIL tamper-rejected:yes/yes FAIL -- EXPECTED: SPHINCS+ round 3.1 signature (no FIPS 205 context / domain-separated message encoding); FIPS 205 verifiers correctly reject it; it verifies under its own round-3.1 verifier (verify_ok in every run)
- `rust-pq`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `rust-pq-cached`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `rust-pq-parallel-8T`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `rust-pq-parallel-cached-8T`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `rustcrypto`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `slhdsa-c`: clever-pq:ok openssl:ok tamper-rejected:yes/yes PASS
- `sphincsplus-sha2-avx2`: clever-pq:FAIL openssl:FAIL tamper-rejected:yes/yes FAIL -- EXPECTED: SPHINCS+ round 3.1 signature (no FIPS 205 context / domain-separated message encoding); FIPS 205 verifiers correctly reject it; it verifies under its own round-3.1 verifier (verify_ok in every run)

## Load

- single before: 04:03:58 up 56 days, 18:47,  7 users,  load average: 3.03, 3.52, 1.93 — top: bun 0.5%; bun 0.4%; kworker/u32:17-btrfs-endio-write 0.4%; dockerd 0.3%; kworker/u32:16-btrfs-endio 0.3%
- single after: 04:06:00 up 56 days, 18:49,  7 users,  load average: 1.29, 2.69, 1.81 — top: bun 0.5%; bun 0.4%; dockerd 0.3%; containerd 0.2%; kworker/u32:17-btrfs-endio-write 0.1%
- multi before: 04:06:00 up 56 days, 18:49,  7 users,  load average: 1.29, 2.69, 1.81 — top: bun 0.5%; bun 0.4%; dockerd 0.3%; containerd 0.2%; kworker/u32:17-btrfs-endio-write 0.1%
- multi after: 04:06:08 up 56 days, 18:49,  7 users,  load average: 2.32, 2.87, 1.88 — top: bun 0.5%; bun 0.4%; dockerd 0.3%; containerd 0.2%; bun 0.1%

## Deviations from the reference harness

- fastslhdsa: prebuilt static library from the same 12003f0 checkout (no zig on host), not rebuilt; fastslhdsa unhardened build therefore not measured on Zen 5
- No BoringSSL / wolfSSL / Botan / PyCryptodome / PQClean clean / SPHINCS+ ref on Zen 5 (not in the requested Zen 5 list)
- liboqs built from source with cmake/ninja installed into a temp venv; temp work dir /tmp/slhdsa-compare-zen5 was a symlink to ~/.cache/slhdsa-compare-zen5 because the /tmp tmpfs user quota was exhausted by other projects; both removed afterwards
- Optional DUMP_FILE hook added to every driver (outside timing) for cross-verification
