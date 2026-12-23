# Benchmarks (`clever-auth`)

Reproducible 11-round paired benchmarks comparing `clever-auth` against native Rust authentication/CBOR/COSE/JWT libraries, OpenSSL 4.1.0, and comparing Clever's direct WebAssembly emitter against its LLVM WebAssembly route.

Raw logs: [bench/results/native-cycles-11r.txt](bench/results/native-cycles-11r.txt) (current), [bench/results/native-11r.txt](bench/results/native-11r.txt) (wall time, before the December 2026 speedups) and [bench/results/wasm-11r.txt](bench/results/wasm-11r.txt).

## Methodology & Fairness

- **Reproduce:** `./bench/run.sh 11` (executes under host-wide `tools/heavy.sh` lock).
- **Compiler Flags (Symmetric Native Tuning):**
  - **CleverLang (`dist/clever_auth.c`):** `clang -O3 -mcpu=native` (zero heap allocation, zero traps, `@noabort(strict)`, `CLEVER_TV=strict`, `Secret<..>` constant-time HMAC-SHA256).
  - **Rust (`bench/rust/`):** `opt-level = 3`, `lto = "fat"`, `codegen-units = 1`, `panic = "abort"`, `RUSTFLAGS="-C target-cpu=native"` (`.cargo/config.toml`).
  - **OpenSSL 4.1.0:** Homebrew `openssl@4` (hand-tuned ARMv8 assembly) with pre-built `EVP_PKEY` and dedicated reused `EVP_MD_CTX` handles.
- **Pre-Timing Verification:** Every workload executes a warmup pass asserting exact return-code and parsed-claim/sign-count agreement across Clever and each baseline before timing starts.
- **Cycles, not time:** the native table counts the process's CPU cycles (`-DBENCH_CYCLES`, macOS), because the host was shared and heavily loaded. Wall time on an idle host is the default build of the same program.
- **Alternating Round Order:** Every round `r ∈ [0, 11)` genuinely alternates execution order (`Clever → Baseline` on even rounds, `Baseline → Clever` on odd rounds). Medians across all 11 rounds are reported.
- **Zero-Copy & Prepared-Handle Baselines:**
  - CBOR (140 B canonical nested map) is benchmarked against **both** idiomatic `ciborium 0.2.2` (`ciborium::de::from_reader::<Value>` over `Cursor::new`, zero-copy reader) **and** zero-alloc wire-level `ciborium-ll 0.2.2` (`Decoder::from(slice)`). `clever-auth` simultaneously enforces RFC 8949 §4.2.1 minimal integer/float encoding, strict UTF-8, and duplicate/unsorted map key rejection on every pass.
  - All three JWT benchmarks (**HS256, ES256, and EdDSA**) pre-build Rust's `jsonwebtoken 10.4.0` `(DecodingKey, Validation)` handle **outside** the timed loop (zero per-call key or validation setup allocations), while `clever-auth` validates the raw key/secret bytes and checks claims on every call.
  - `jsonwebtoken 10.4.0` uses its pure-Rust `rust_crypto` backend (`p256 0.13.2`, `ed25519-dalek 2.2.0`, `hmac 0.12.1`, `sha2 0.10.9`). Because RustCrypto's `p256` is slower than hand-tuned C/asm implementations, we also include direct **OpenSSL 4.1.0** ARMv8-assembly rows (`WebAuthn ES256/EdDSA vs OpenSSL*`, where OpenSSL verifies only the raw signature over pre-hashed data while `clever-auth` runs the entire WebAuthn assertion pipeline).
  - On JWT HS256 both sides use the ARMv8 SHA-256 instructions; `clever-auth` does so on compiler-checked `Secret<..>` vectors, so key and state bytes never reach a branch or an index.
  - WebAssembly runs under `node --no-maglev` (`Node.js v24.14.1`) with alternating rounds between `dist/clever_auth.wasm` (`--direct`) and `dist/clever_auth.llvm.wasm` (`-O3`).

---

## 1. Native Head-to-Head (Apple M5, 11 Alternating Rounds, thousands of CPU cycles per operation)

| Workload | Baseline | Clever (kcyc) | Baseline (kcyc) | Speedup (Base / Clever) |
| :--- | :--- | ---: | ---: | ---: |
| **CBOR Validate vs Value (140B)** | ciborium 0.2.2 (Cursor) | **0.423** | 3.526 | **8.34x** |
| **CBOR Validate vs Wire (140B)** | ciborium-ll 0.2.2 (0-alloc) | **0.418** | 1.328 | **3.18x** |
| **COSE_Sign1 ES256 Verify** | coset 0.3.8 + p256 | **133.069** | 708.608 | **5.33x** |
| **COSE_Sign1 EdDSA Verify** | coset 0.3.8 + ed25519-dalek | **113.344** | 135.614 | **1.20x** |
| **JWT HS256 Verify (Secret CT)** | jsonwebtoken 10.4.0 (prep) | **1.920** | 8.182 | **4.26x** |
| **JWT ES256 Verify** | jsonwebtoken 10.4.0 (prep) | **122.266** | 670.499 | **5.48x** |
| **JWT EdDSA Verify** | jsonwebtoken 10.4.0 (prep) | **98.545** | 110.107 | **1.12x** |
| **WebAuthn Assertion (ES256)** | Rust (coset+serde+p256) | **129.200** | 667.911 | **5.17x** |
| **WebAuthn Assertion (EdDSA)** | Rust (coset+serde+dalek) | **107.408** | 131.730 | **1.23x** |
| **WebAuthn ES256 vs OpenSSL\*** | OpenSSL 4.1.0 (sig only) | **126.187** | 166.104 | **1.32x** |
| **WebAuthn EdDSA vs OpenSSL\*** | OpenSSL 4.1.0 (sig only) | **111.156** | 224.612 | **2.02x** |

\* OpenSSL verifies only the signature; `clever-auth` runs the whole WebAuthn assertion.

### x86-64 (AMD EPYC 9B45, Zen 5)

Wall time on a shared host (5 rounds), so read only the ratios: ES256 is `4.7x`-`5.0x` vs Rust and `1.27x` vs OpenSSL. HS256 ties `jsonwebtoken` (`0.99x`) because Clever 0.4.2 has no SHA-NI lowering while `sha2` uses SHA-NI. **EdDSA is slower than Rust** (`0.41x`-`0.48x`): `ed25519-dalek` selects a vector backend there.

---

## 2. WebAssembly Paired Benchmark, before the December 2026 speedups (`node --no-maglev`, 11 Alternating Rounds)

**Current modules** (5 rounds, loaded host, ratios only; above 1 is faster than before):

| Workload | LLVM, same compiler | LLVM, vs previous `dist/` | Direct, same compiler | Direct, vs previous `dist/` |
| :--- | ---: | ---: | ---: | ---: |
| CBOR validate (140 B) | 1.31x | 1.40x | 2.40x | **0.47x** |
| JWT HS256 | 1.01x | **0.73x** | 1.73x | 1.12x |
| JWT ES256 | 1.41x | 1.47x | 1.56x | 1.65x |

"Same compiler" builds the old sources with Clever 0.4.2. The two entries below 1 are slowdowns that come with that compiler, not with the source changes. The table below predates both.

Both `dist/clever_auth.wasm` (Clever's direct emitter, 3.41 MB) and `dist/clever_auth.llvm.wasm` (LLVM `-O3`, 462 KB) are built with `--require-noabort` and verified to have **0 reachable trap checks** (`tools/wasm_traps.py`).

| Workload | Direct Wasm (us/op) | LLVM Wasm (us/op) | LLVM / Direct |
| :--- | ---: | ---: | ---: |
| **CBOR Validate (140 B)** | 0.218 us | **0.170 us** | 1.28x |
| **JWT HS256 Verify (`Secret` CT)** | 2.027 us | **1.590 us** | 1.27x |
| **JWT ES256 Verify (P-256)** | 148.985 us | **113.244 us** | 1.32x |
| **WebAuthn AuthData Parse** | 0.015 us | **0.014 us** | 1.05x |
