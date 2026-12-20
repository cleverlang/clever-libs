# Changelog

## 0.2.0 (2026-12-11)

### Added

- **Prepared keys for ML-KEM and ML-DSA.** A key that is used many times can now be expanded once, and every later operation skips the matrix sampling, hashing and NTTs that depend only on the key. Outputs are byte-identical to the plain API.
  - **ML-KEM-768 / 1024:**
    - `pq_mlkem{768,1024}_prepare_ek` and `_prepare_dk` validate the key (FIPS 203 §7.2 / §7.3) and fill caller-owned buffers.
    - `pq_mlkem{768,1024}_encaps_prepared_internal` and `_decaps_prepared` use them.
  - **ML-DSA-44 / 65 / 87:**
    - `pq_mldsa{44,65,87}_prepare_pk` expands a public key.
    - `pq_mldsa{44,65,87}_prepare_sk` expands a secret key. It also recomputes `t = A·s1 + s2` and returns false unless `t0` and `tr` match.
    - `pq_mldsa{44,65,87}_sign_prepared` and `_verify_prepared` are pure ML-DSA with a context.
  - **Rust binding:**
    - `MlKemParam::prepare_encaps_key` returns a `PreparedEncapsKey` and `prepare_decaps_key` returns a `PreparedDecapsKey`.
    - `MlDsaParam::prepare_public_key` returns a `PreparedPublicKey` and `prepare_secret_key` returns a `PreparedSecretKey`.
    - Secret caches are wiped on drop.
  - **Wasm:** both Wasm modules export the same functions.
  - **Cache format:** prepared buffers are opaque, in-memory caches for one build. They are not a wire format. Callers who own the C buffers must wipe the secret ones (`pdk`, `psk`) themselves.
- **Buffer sizes.** C callers allocate these. The header declares every cache as `uint8_t *`, and any byte alignment works (tested with odd addresses under UBSan):

| Set | Public cache | Secret cache |
|---|---|---|
| ML-KEM-768 | `pek`: 3088 × `uint16_t` (6176 B) | `pdk`: 784 × `uint16_t` (1568 B) |
| ML-KEM-1024 | `pek`: 5136 × `uint16_t` (10272 B) | `pdk`: 1040 × `uint16_t` (2080 B) |
| ML-DSA-44 | `ppk`: 5136 × `uint32_t` (20544 B) | `psk`: 3080 × `uint32_t` (12320 B) |
| ML-DSA-65 | `ppk`: 9232 × `uint32_t` (36928 B) | `psk`: 4360 × `uint32_t` (17440 B) |
| ML-DSA-87 | `ppk`: 16400 × `uint32_t` (65600 B) | `psk`: 5896 × `uint32_t` (23584 B) |

  `prepare_dk` and `prepare_sk` also fill the public cache. Decapsulation and signing take both caches. When a `prepare_*` call returns false, do not use the caches, and still wipe the secret one.
- **Speed (Apple M5 Max, 15 paired rounds):**
  - Prepared ML-KEM-768 encaps takes 1.98 µs (plain: 5.32 µs).
  - Prepared ML-DSA-65 verify takes 5.64 µs (plain: 17.66 µs).
  - Against rscrypto 0.14.0's prepared keys, clever-pq's are faster on all 10 operations: geomean 1.38× on M5 Max and 1.58× on Zen 5. Preparing a key is faster too.
- **rscrypto 0.14.0 in the benchmarks:** ML-KEM, ML-DSA and SLH-DSA, with byte-for-byte checks before timing. The harness and build script are in `bench/rscrypto/`, and the results are in `BENCHMARKS.md`.
- **Tests:**
  - `tests/c/test_prepared.c` checks prepared against plain on random keys, plus tampering and invalid-key cases. It is in the gate, natively and under ASan/UBSan.
  - The Wasm gate now also runs the prepared API on the NIST ACVP vectors (455 assertions per module).

### Notes

- **Bindings:** only C/C++, both Wasm modules and Rust expose prepared keys so far. The Python, Node, Go, Zig, Swift, Ruby, Java and .NET bindings have the plain API only.
- **Platforms:**
  - rscrypto was measured on Apple M5 Max and AMD EPYC 9B45 (Zen 5).
  - The prepared code was executed on arm64 (native, ASan/UBSan and `CLEVER_NO_HW`), on Zen 5 with AVX-512 (`test_prepared` and ACVP), in both Wasm modules, and on x86-64 Linux and Windows through the Rust binding in CI.

### Changed

- ML-KEM encryption/decryption and ML-DSA signing now share one core between the plain and prepared paths. The plain path's speed is unchanged: a paired run against 0.1.0 measured within ±2.7% on all 15 operations.
- 160/160 exports are `@noabort(strict)` (was 140/140).

### Fixed

- `bench/pair.sh` now also renames the baseline's `slhdsa_*` exports, so the paired build links again.

## 0.1.0

Initial release: ML-KEM-768/1024, ML-DSA-44/65/87 and all 12 SLH-DSA sets, with bindings for 11 languages.
