# Benchmarks

clever-x509 against OpenSSL 4.1.0 and rustls-webpki 0.103.16 (aws-lc-rs 1.19.0), in one
process, on the same DER bytes. Run with `bench/run.sh` (raw output in `bench/results/`).

- **Machine:** Apple M5 Max, macOS. The run holds the host-wide lock (nothing else built or
  tested beside it) and started at a 1-minute load average of 2.95.
- **Builds:** clever-x509 `dist/clever_x509.c` with `clang -O3 -mcpu=native`; OpenSSL
  from Homebrew `openssl@4` (its own assembly); webpki `--release`, `-C target-cpu=native`,
  LTO, aws-lc-rs (its own assembly).
- **Method:** 15 rounds; in each round every implementation runs each operation for about
  150 ms, in turn, so drift affects all of them alike. Reported: the median ns per
  operation over the rounds (min/max in the raw file). Native min/max were within 2% of
  the median except OpenSSL's RSA row, which had one slow round (+24%); several wasm rows
  had one or two slow rounds (up to +29%). The median ignores both.
- **Inputs:** `tests/certs`: for each algorithm a root CA, an intermediate CA and a TLS
  server certificate for `example.com`/`www.example.com`, shaped like WebPKI certificates
  (critical basicConstraints, keyUsage, SKI/AKI, extKeyUsage serverAuth).

## What each side does

| | clever-x509 | OpenSSL | webpki |
|---|---|---|---|
| parse | `x509_parse`: the whole certificate, every rule of DESIGN.md §4 (names walked, UTF-8 checked, every extension parsed and validated, the key decoded, an EC key checked to be on its curve) | `d2i_X509` + `X509_free`: a full decode into allocated structures | `EndEntityCert::try_from`: locates the fields and extensions; validation happens later, during path building |
| verify | `x509_verify`: parses the chain **and the anchor** on every call, builds and validates the path, checks the host | `X509_verify_cert` with a kept `X509_STORE`, `X509_V_FLAG_X509_STRICT`, the host and purpose | `verify_for_usage` with kept anchors (re-derived from DER per call; borrowing, cheap) + `verify_is_valid_for_subject_name` |

Both comparisons slightly favour the others: Clever re-parses the trust anchor on every
call, which they don't. And webpki's parse does much less work than Clever's.

## Native results

| operation | algorithm | clever-x509 | OpenSSL 4.1.0 | webpki 0.103 | vs OpenSSL | vs webpki |
|---|---|---:|---:|---:|---|---|
| parse | Ed25519 cert | **185 ns** | 6,842 ns | 91 ns | **37× faster** | 2.0× slower |
| parse | P-256 cert | **308 ns** | 9,849 ns | 91 ns | **32× faster** | 3.4× slower |
| parse | RSA-2048 cert | **206 ns** | 8,088 ns | 91 ns | **39× faster** | 2.3× slower |
| verify | 3-cert Ed25519 chain | **33.4 µs** | 96.7 µs | 34.7 µs | **2.9× faster** | **1.04× faster** (a narrow win) |
| verify | 3-cert P-256 chain | **69.3 µs** | 89.7 µs | 51.3 µs | **1.3× faster** | 1.35× slower |
| verify | 3-cert RSA-2048 chain | **39.6 µs** | 45.3 µs | 18.4 µs | **1.14× faster** | 2.15× slower |

The verdict, without rounding it up:

- **Against OpenSSL 4.1.0: clever-x509 wins every row.** Parsing is 32–39× faster
  (no allocation, no object construction). Verification is 1.14–2.9× faster: OpenSSL's
  `X509_verify_cert` carries a lot of fixed cost (store lookups, chain construction,
  policy machinery) on top of its fast assembly signature code.
- **Against rustls-webpki: one narrow win, five losses.**
  - Ed25519 chain verification is a narrow win (3.9%).
  - P-256 loses by 1.35×: aws-lc's hand-written P-256 assembly against Clever's
    generic Montgomery field code.
  - RSA-2048 loses by 2.15×: aws-lc's assembly bignum against Clever's portable C
    Montgomery multiplication. An RSA-2048 signature check costs about 19 µs in
    clever-x509 and about 7 µs in aws-lc.
  - Parsing loses by 2.0–3.4×, because webpki parses lazily and clever-x509 validates
    the whole certificate up front. The P-256 row is the slowest because it includes
    the on-curve check of the public key.
- **Where the time goes in clever-x509:** signature verification dominates every chain
  (each chain is two signatures); parsing three certificates and building the path costs
  about 1 µs.

## WebAssembly (node 24)

| operation | algorithm | `clever wasm --direct` | LLVM route | faster |
|---|---|---:|---:|---|
| parse | Ed25519 cert | 402 ns | 235 ns | LLVM, 1.7× |
| parse | P-256 cert | 694 ns | 437 ns | LLVM, 1.6× |
| parse | RSA-2048 cert | 443 ns | 258 ns | LLVM, 1.7× |
| verify | Ed25519 chain | 145 µs | 129 µs | LLVM, 1.13× |
| verify | P-256 chain | 298 µs | 226 µs | LLVM, 1.32× |
| verify | RSA-2048 chain | **115 µs** | 180 µs | **direct, 1.56×** |

Both modules give native's exact answers on all 9,807 x509-limbo cases and the fuzz
corpus (`tests/wasm/replay.mjs`). The direct emitter wins RSA (why was not
investigated here), LLVM wins the rest. Wasm costs 3–4× native.

## Changes that mattered (this repository's history)

| change | effect |
|---|---|
| index helpers expanded at their uses (Clever's C backend copied a 64 KiB table before any index containing a call) | stack frame 5.2 MB → 71 KB; much of the parse and verify time |
| caller-owned work table | no 64 KiB clear per call; fits wasm's 64 KiB stack |
| RSA: FIOS Montgomery, literal 2048/4096-bit loops unrolled ×4, no fixed-length loops | one RSA-2048 signature 36 → 19 µs |
| parse: DER short-form fast path (with two laws), bounded duplicate-extension scan | parse ~300 → ~190 ns |

## Reproducing

```
tests/suites/fetch.sh     # not needed for the benchmark itself
bench/run.sh 15 150       # rounds, ms per run; takes the host lock
```

Numbers from a loaded machine or another CPU will differ. The ratios between
implementations are what this file claims.
