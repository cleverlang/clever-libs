# Benchmarks (`clever-auth`)

Reproducible 11-round paired benchmarks comparing `clever-auth` against native Rust authentication/CBOR/COSE/JWT libraries and comparing Clever's direct WebAssembly emitter against its LLVM WebAssembly route.

Raw logs: [bench/results/native-11r.txt](bench/results/native-11r.txt) and [bench/results/wasm-11r.txt](bench/results/wasm-11r.txt).

## Methodology & Fairness

- **Reproduce:** `./bench/run.sh 11` (executes under host-wide `tools/heavy.sh` lock).
- **Compiler Flags (Symmetric Native Tuning):**
  - **CleverLang (`dist/clever_auth.c`):** `clang -O3 -mcpu=native` (zero heap allocation, zero traps, `@noabort(strict)`, `CLEVER_TV=strict`, `Secret<..>` constant-time HMAC-SHA256).
  - **Rust (`bench/rust/`):** `opt-level = 3`, `lto = "fat"`, `codegen-units = 1`, `panic = "abort"`, `RUSTFLAGS="-C target-cpu=native"` (`.cargo/config.toml`).
- **Pre-Timing Verification:** Every workload executes a warmup pass asserting exact return-code and parsed-claim/sign-count agreement across Clever and Rust before timing starts.
- **Alternating Round Order:** Every round `r ∈ [0, 11)` genuinely alternates execution order (`Clever → Rust` on even rounds, `Rust → Clever` on odd rounds). Medians across all 11 rounds are reported.
- **Zero-Copy & Fair Baselines:**
  - CBOR is benchmarked against **both** idiomatic `ciborium 0.2.2` (`ciborium::de::from_reader::<Value>` over `Cursor::new`, zero-copy reader) **and** zero-alloc wire-level `ciborium-ll 0.2.2` (`Decoder::from(slice)`). Note that `clever-auth` simultaneously enforces RFC 8949 §4.2.1 minimal integer/float encoding, strict UTF-8, and duplicate/unsorted map key rejection on every pass.
  - JWT ES256 and EdDSA pre-build Rust's `jsonwebtoken::DecodingKey` **outside** the timed loop so Rust is not penalized for key setup, while `clever-auth` parses and validates the raw uncompressed P-256 / Ed25519 public key bytes on every call.
  - `jsonwebtoken 10.4.0` uses its pure-Rust `rust_crypto` backend (`p256 0.13.2`, `ed25519-dalek 2.2.0`, `hmac 0.12.1`, `sha2 0.10.9`), matching `clever-auth`'s pure-language cryptographic stack (using ARMv8 SHA instructions where available).
  - WebAssembly runs under `node --no-maglev` (`Node.js v24.14.1`) with alternating rounds between `dist/clever_auth.wasm` (`--direct`) and `dist/clever_auth.llvm.wasm` (`-O3`).

---

## 1. Native Head-to-Head (11 Alternating Rounds)

| Workload | Rust Baseline | Clever (us/op) | Rust (us/op) | Speedup (Rust / Clever) |
| :--- | :--- | ---: | ---: | ---: |
| **CBOR Validate vs Value (200 B)** | `ciborium 0.2.2` (`Cursor`) | **0.113 us** | 0.729 us | **6.46x** |
| **CBOR Validate vs Wire (200 B)** | `ciborium-ll 0.2.2` (0-alloc) | **0.109 us** | 0.243 us | **2.22x** |
| **COSE_Sign1 ES256 Verify** | `coset 0.3.8` + `p256 0.13.2` | **35.616 us** | 135.756 us | **3.81x** |
| **COSE_Sign1 EdDSA Verify** | `coset 0.3.8` + `ed25519-dalek 2.2.0` | **18.673 us** | 22.968 us | **1.23x** |
| **JWT HS256 Verify (`Secret` CT)** | `jsonwebtoken 10.4.0` (`rust_crypto`) | **1.617 us** | 1.737 us | **1.07x** |
| **JWT ES256 Verify** | `jsonwebtoken 10.4.0` (`rust_crypto`) | **35.393 us** | 138.017 us | **3.90x** |
| **JWT EdDSA Verify** | `jsonwebtoken 10.4.0` (`rust_crypto`) | **17.104 us** | 20.621 us | **1.21x** |
| **WebAuthn Assertion (ES256 DER)** | Rust (`coset` + `serde_json` + `p256`) | **34.972 us** | 134.129 us | **3.84x** |
| **WebAuthn Assertion (EdDSA)** | Rust (`coset` + `serde_json` + `dalek`) | **18.686 us** | 22.435 us | **1.20x** |

*Result: **9/9 wins** for `clever-auth` (1.07x–6.46x faster), with zero heap allocations, zero trap sites, and compiler-enforced `Secret<..>` constant-time HMAC-SHA256.*

---

## 2. WebAssembly Paired Benchmark (`node --no-maglev`, 11 Alternating Rounds)

Both `dist/clever_auth.wasm` (Clever's direct emitter, 3.41 MB) and `dist/clever_auth.llvm.wasm` (LLVM `-O3`, 462 KB) are built with `--require-noabort` and verified to have **0 reachable trap checks** (`tools/wasm_traps.py`).

| Workload | Direct Wasm (us/op) | LLVM Wasm (us/op) | LLVM / Direct |
| :--- | ---: | ---: | ---: |
| **CBOR Validate (134 B)** | 0.217 us | **0.171 us** | 1.27x |
| **JWT HS256 Verify (`Secret` CT)** | 2.044 us | **1.584 us** | 1.29x |
| **JWT ES256 Verify (P-256)** | 148.346 us | **112.436 us** | 1.32x |
| **WebAuthn AuthData Parse** | 0.015 us | **0.014 us** | 1.07x |
