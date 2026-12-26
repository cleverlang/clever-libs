# clever-auth

Formally verified, memory-safe, zero-allocation, constant-time **CBOR (RFC 8949 Deterministic & CTAP2 Canonical) + COSE (RFC 9052) + JWS/JWT (RFC 7515/7519) + WebAuthn/FIDO2 Assertion Verifier** written in CleverLang, with a C header ([`include/clever_auth.h`](include/clever_auth.h)) over native libraries built straight from LLVM IR (`CLEVER_CACHE=$PWD/crypto/auth/vendor python3 tools/ffi/ship.py crypto/auth`, from the repository root). `tools/dist.sh` builds C99 and WebAssembly into the ignored `out/dist/`.

## Security & Verification Guarantees

| Property | Verification |
| :--- | :--- |
| **Zero Aborts / Traps (C & Wasm)** | **20/20** exports `@noabort(strict)` ([tests/noabort.expect](tests/noabort.expect)); `tools/sites.py` reports **0 trap sites in `src/`** on both C and Wasm (3 unreachable sites in unused vendored `crypto::P256` functions); **0** `__builtin_trap` in `out/dist/clever_auth.c`; **0** reachable trap checks in both `out/dist/clever_auth.wasm` and `out/dist/clever_auth.llvm.wasm` (`tools/wasm_traps.py`). |
| **Memory & Stack Safety** | **0 `unsafe`**, **0 heap allocations** on hot paths, **0 recursion** (bounded explicit stacks, max depth 32), `CLEVER_TV=strict` translation validation on all `out/dist/` artifacts. |
| **Constant-Time Secrets** | `Secret<..>` types across HMAC-SHA256 key derivation, SHA-256 compression, and MAC comparison; verified by `clever secrets` with **1 audited `declassify`** ([tests/declassify.expect](tests/declassify.expect): `hmac.clvr ctEqSecret32`). |
| **Clever Kernel Laws** | **30/30** SAT-certified `proof by bv` / `proof by decide` laws in [src/laws.clvr](src/laws.clvr) (0 `sorry`). |
| **Standalone Lean 4 Kernel Proofs** | **64** hand-written theorems (+ 22 Lean-generated auxiliaries audited) in [proofs/AuthProofs/](proofs/AuthProofs/) (`leanprover/lean4:v4.34.0`, zero Mathlib, 0 `sorry`/`axiom`/`admit`/`native_decide`, kernel-audited via [Audit.lean](proofs/AuthProofs/Audit.lean)). |
| **Official Vectors & Fuzzing** | **198** RFC 8949 / 4648 / 4231 / 9052 / 7515 / 7519 / WebAuthn assertions (`-O3` + ASan/UBSan); **205,000** ASan/UBSan differential fuzz cases vs `ciborium 0.2.2`, `coset 0.3.8`, `jsonwebtoken 10.4.0`, OpenSSL 4.1.0, and Rust WebAuthn stack (0 crashes, 0 divergences); **10,032** assertions + **5,000** fuzz cases on both Wasm modules (`node --no-maglev`). |

## What Is Implemented

1. **Strict RFC 8949 Deterministic (§4.2.1) & CTAP2 Canonical (§6) CBOR (`src/cbor.clvr`):**
   - Rejects indefinite-length items and stray `0xff` break codes.
   - Rejects non-minimal integer/length encodings and non-canonical float encodings / NaNs.
   - Rejects **unsorted and duplicate map keys** (adjacent comparison over both RFC 8949 bytewise and CTAP2 length-first strict total orders).
   - Rejects invalid RFC 3629 UTF-8 in text strings, reserved additional info (`28..30`), invalid simple values (`< 32` with `ai = 24`), depth `> 32`, truncation, and trailing garbage.
   - Includes minimal canonical CBOR encoder and zero-copy integer/text map lookup.
2. **COSE_Key & COSE_Sign1 (`src/cose.clvr`, RFC 9052 / 9053):**
   - Verifies ES256 (ECDSA P-256 + SHA-256) and EdDSA (Ed25519), tagged (Tag 18) or untagged, embedded or detached payloads, with external AAD.
   - Zero-allocation streaming `Sig_structure` hashing into SHA-256 / SHA-512.
   - Rejects duplicate keys in `COSE_Key` / headers, `alg`/`crit` in unprotected headers, unknown `crit` labels, private key `-4` in public `COSE_Key`, off-curve points, and algorithm/key-type confusion.
3. **Strict JWS / JWT (`src/jwt.clvr`, `src/b64url.clvr`, `src/json.clvr`, `src/hmac.clvr`, RFC 7515 / 7519):**
   - Strict canonical unpadded Base64url rejecting `'='` padding, non-alphabet characters, `len % 4 == 1`, and non-zero trailing bits.
   - Strict RFC 8259 JSON object parser rejecting semantic duplicate keys (after `\uXXXX` unescaping) in both header and payload.
   - Explicitly rejects `alg: "none"` (all case and JSON-escape variants), unknown `crit`, `b64: false`, and algorithm/key confusion.
   - Verifies **HS256** (constant-time `Secret<..>` HMAC-SHA256), **ES256** (P-256), and **EdDSA** (Ed25519), enforcing `exp`, `nbf`, `iat`, `iss`, and `aud` (string or array).
4. **WebAuthn / FIDO2 Level 2 & 3 (`src/webauthn.clvr`):**
   - Parses and validates `authenticatorData` (`rpIdHash`, bitflags, `signCount`, optional `AT` attested credential data with CTAP2 `COSE_Key`, optional `ED` CBOR extensions, no trailing bytes).
   - Enforces `UP`, optional `UV`, `BS ⇒ BE` backup-state invariant, reserved bit rejection, `rpIdHash == SHA-256(rpId)`, sign-count monotonicity, `clientDataJSON` (`type`, canonical Base64url `challenge`, `origin`, `crossOrigin`, zero duplicate keys), and ES256 (strict ASN.1 DER) / EdDSA signature verification.

## Performance Highlights

11-round alternating paired benchmarks in **CPU cycles** on Apple M5 (`-O3 -mcpu=native` vs `-C target-cpu=native` fat-LTO Rust with prepared handles & OpenSSL 4.1.0); see [BENCHMARKS.md](BENCHMARKS.md) for the method, x86-64 and WebAssembly:

- **CBOR Validate (140 B):** **0.42 kcyc** (`8.34x` vs `ciborium 0.2.2`, `3.18x` vs zero-alloc `ciborium-ll 0.2.2`)
- **COSE_Sign1 ES256 / EdDSA:** **133 kcyc** (`5.33x` vs `coset` + `p256`) / **113 kcyc** (`1.20x` vs `coset` + `ed25519-dalek`)
- **JWT HS256 (`Secret` CT) / ES256 / EdDSA:** **1.92 kcyc** (`4.26x`) / **122 kcyc** (`5.48x`) / **99 kcyc** (`1.12x`) vs prepared `jsonwebtoken 10.4.0` (`rust_crypto`)
- **WebAuthn Assertion ES256 / EdDSA:** **129 kcyc** (`5.17x` vs Rust `p256`, `1.32x` vs OpenSSL 4.1.0 sig-only) / **107 kcyc** (`1.23x` vs Rust `dalek`, `2.02x` vs OpenSSL 4.1.0 sig-only)
- **Slower on x86-64 (Zen 5):** EdDSA is about `0.5x` of `ed25519-dalek`'s vector backend, and HS256 only ties, because Clever 0.4.2 has no SHA-NI lowering.

## Running Verification & Benchmarks

```bash
./tests/run.sh        # Full gate: proofs, Lean audit, secrets, 0-trap C/Wasm, RFC vectors, 205k ASan/UBSan fuzz, Wasm --no-maglev, include/ check
./bench/run.sh 11     # 11-round paired native & WebAssembly benchmarks
./tools/dist.sh       # Regenerate include/clever_auth.h and out/dist/clever_auth.{c,wasm,llvm.wasm}
```
