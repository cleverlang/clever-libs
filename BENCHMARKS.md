# Benchmarks (`clever-auth`)

Reproducible 11-round paired benchmarks comparing `clever-auth` against native Rust authentication/CBOR/COSE/JWT libraries, OpenSSL 4.1.0, and comparing Clever's direct WebAssembly emitter against its LLVM WebAssembly route.

Raw logs: [bench/results/native-11r.txt](bench/results/native-11r.txt) and [bench/results/wasm-11r.txt](bench/results/wasm-11r.txt).

## Methodology & Fairness

- **Reproduce:** `./bench/run.sh 11` (executes under host-wide `tools/heavy.sh` lock).
- **Compiler Flags (Symmetric Native Tuning):**
  - **CleverLang (`dist/clever_auth.c`):** `clang -O3 -mcpu=native` (zero heap allocation, zero traps, `@noabort(strict)`, `CLEVER_TV=strict`, `Secret<..>` constant-time HMAC-SHA256).
  - **Rust (`bench/rust/`):** `opt-level = 3`, `lto = "fat"`, `codegen-units = 1`, `panic = "abort"`, `RUSTFLAGS="-C target-cpu=native"` (`.cargo/config.toml`).
  - **OpenSSL 4.1.0:** Homebrew `openssl@4` (hand-tuned ARMv8 assembly) with pre-built `EVP_PKEY` and dedicated reused `EVP_MD_CTX` handles.
- **Pre-Timing Verification:** Every workload executes a warmup pass asserting exact return-code and parsed-claim/sign-count agreement across Clever and each baseline before timing starts.
- **Alternating Round Order:** Every round `r ∈ [0, 11)` genuinely alternates execution order (`Clever → Baseline` on even rounds, `Baseline → Clever` on odd rounds). Medians across all 11 rounds are reported.
- **Zero-Copy & Prepared-Handle Baselines:**
  - CBOR (140 B canonical nested map) is benchmarked against **both** idiomatic `ciborium 0.2.2` (`ciborium::de::from_reader::<Value>` over `Cursor::new`, zero-copy reader) **and** zero-alloc wire-level `ciborium-ll 0.2.2` (`Decoder::from(slice)`). `clever-auth` simultaneously enforces RFC 8949 §4.2.1 minimal integer/float encoding, strict UTF-8, and duplicate/unsorted map key rejection on every pass.
  - All three JWT benchmarks (**HS256, ES256, and EdDSA**) pre-build Rust's `jsonwebtoken 10.4.0` `(DecodingKey, Validation)` handle **outside** the timed loop (zero per-call key or validation setup allocations), while `clever-auth` validates the raw key/secret bytes and checks claims on every call.
  - `jsonwebtoken 10.4.0` uses its pure-Rust `rust_crypto` backend (`p256 0.13.2`, `ed25519-dalek 2.2.0`, `hmac 0.12.1`, `sha2 0.10.9`). Because RustCrypto's `p256` is slower than hand-tuned C/asm implementations, we also include direct **OpenSSL 4.1.0** ARMv8-assembly rows (`WebAuthn ES256/EdDSA vs OpenSSL*`, where OpenSSL verifies only the raw signature over pre-hashed data while `clever-auth` runs the entire WebAuthn assertion pipeline).
  - On JWT HS256, `clever-auth` runs compiler-checked `Secret<..>` software SHA-256 (to guarantee constant-time dataflow across all secret bytes), whereas `sha2 0.10.9` uses ARMv8 SHA-256 hardware instructions.
  - WebAssembly runs under `node --no-maglev` (`Node.js v24.14.1`) with alternating rounds between `dist/clever_auth.wasm` (`--direct`) and `dist/clever_auth.llvm.wasm` (`-O3`).

---

## 1. Native Head-to-Head (11 Alternating Rounds)

| Workload | Baseline | Clever (us/op) | Baseline (us/op) | Speedup (Base / Clever) |
| :--- | :--- | ---: | ---: | ---: |
| **CBOR Validate vs Value (140 B)** | `ciborium 0.2.2` (`Cursor`) | **0.108 us** | 0.687 us | **6.36x** |
| **CBOR Validate vs Wire (140 B)** | `ciborium-ll 0.2.2` (0-alloc) | **0.104 us** | 0.237 us | **2.28x** |
| **COSE_Sign1 ES256 Verify** | `coset 0.3.8` + `p256 0.13.2` | **35.491 us** | 133.086 us | **3.75x** |
| **COSE_Sign1 EdDSA Verify** | `coset 0.3.8` + `ed25519-dalek 2.2.0` | **18.644 us** | 22.719 us | **1.22x** |
| **JWT HS256 Verify (`Secret` CT)** | `jsonwebtoken 10.4.0` (prepared) | 1.580 us | **1.524 us** | **0.96x** (near-tie) |
| **JWT ES256 Verify** | `jsonwebtoken 10.4.0` (prepared) | **34.740 us** | 132.880 us | **3.82x** |
| **JWT EdDSA Verify** | `jsonwebtoken 10.4.0` (prepared) | **16.804 us** | 19.927 us | **1.19x** |
| **WebAuthn Assertion (ES256 DER)** | Rust (`coset` + `serde_json` + `p256`) | **34.725 us** | 133.073 us | **3.83x** |
| **WebAuthn Assertion (EdDSA)** | Rust (`coset` + `serde_json` + `dalek`) | **18.782 us** | 22.543 us | **1.20x** |
| **WebAuthn ES256 vs OpenSSL\*** | OpenSSL 4.1.0 (sig-only, ARMv8 asm) | 34.708 us | **31.265 us** | **0.90x** |
| **WebAuthn EdDSA vs OpenSSL\*** | OpenSSL 4.1.0 (sig-only, ARMv8 asm) | **18.765 us** | 37.827 us | **2.02x** |

*Summary vs Rust (`-C target-cpu=native` LTO, prepared handles): **8 wins, 1 near-tie (`0.96x` on `Secret<..>` software HS256)**. vs OpenSSL 4.1.0 sig-only assembly: full WebAuthn pipeline is `0.90x` on ES256 and `2.02x` faster on EdDSA.*

---

## 2. WebAssembly Paired Benchmark (`node --no-maglev`, 11 Alternating Rounds)

Both `dist/clever_auth.wasm` (Clever's direct emitter, 3.41 MB) and `dist/clever_auth.llvm.wasm` (LLVM `-O3`, 462 KB) are built with `--require-noabort` and verified to have **0 reachable trap checks** (`tools/wasm_traps.py`).

| Workload | Direct Wasm (us/op) | LLVM Wasm (us/op) | LLVM / Direct |
| :--- | ---: | ---: | ---: |
| **CBOR Validate (140 B)** | 0.218 us | **0.170 us** | 1.28x |
| **JWT HS256 Verify (`Secret` CT)** | 2.027 us | **1.590 us** | 1.27x |
| **JWT ES256 Verify (P-256)** | 148.985 us | **113.244 us** | 1.32x |
| **WebAuthn AuthData Parse** | 0.015 us | **0.014 us** | 1.05x |
