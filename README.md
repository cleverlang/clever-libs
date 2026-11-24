# clever-auth

Formally verified, memory-safe, zero-allocation, constant-time **CBOR (RFC 8949 Deterministic & CTAP2 Canonical) + COSE (RFC 9052) + JWS/JWT (RFC 7515/7519) + WebAuthn/FIDO2 Assertion Verifier** written in CleverLang, shipping drop-in C99 (`dist/clever_auth.c`, `dist/clever_auth.h`) and WebAssembly (`dist/clever_auth.wasm`, `dist/clever_auth.llvm.wasm`) artifacts.

## Security & Verification Guarantees

| Property | Verification |
| :--- | :--- |
| **Zero Aborts / Traps (C & Wasm)** | **20/20** exports `@noabort(strict)` ([tests/noabort.expect](tests/noabort.expect)); `tools/sites.py` reports **0 trap sites** in `src/` on both C and Wasm; **0** `__builtin_trap` in `dist/clever_auth.c`; **0** reachable trap checks in both `dist/clever_auth.wasm` and `dist/clever_auth.llvm.wasm` (`tools/wasm_traps.py`). |
| **Memory & Stack Safety** | **0 `unsafe`**, **0 heap allocations** on hot paths, **0 recursion** (bounded explicit stacks, max depth 32), `CLEVER_TV=strict` translation validation on all `dist/` artifacts. |
| **Constant-Time Secrets** | `Secret<..>` types across HMAC-SHA256 key derivation, SHA-256 compression, and MAC comparison; verified by `clever secrets` with **1 audited `declassify`** ([tests/declassify.expect](tests/declassify.expect): `hmac.clv ctEqSecret32`). |
| **Clever Kernel Laws** | **26/26** SAT-certified `proof by bv` / `proof by decide` laws in [src/laws.clv](src/laws.clv) (0 `sorry`). |
| **Standalone Lean 4 Kernel Proofs** | **86/86** theorems in [proofs/AuthProofs/](proofs/AuthProofs/) (`leanprover/lean4:v4.34.0`, zero Mathlib, 0 `sorry`/`axiom`/`admit`/`native_decide`, kernel-audited via [Audit.lean](proofs/AuthProofs/Audit.lean)). |
| **Official Vectors & Fuzzing** | **198** RFC 8949 / 4648 / 4231 / 9052 / 7515 / 7519 / WebAuthn assertions (`-O3` + ASan/UBSan); **205,000** ASan/UBSan differential fuzz cases vs `ciborium 0.2.2`, `coset 0.3.8`, `jsonwebtoken 10.4.0`, OpenSSL 4.1.0, and Rust WebAuthn stack (0 crashes, 0 divergences); **10,032** assertions + **5,000** fuzz cases on both Wasm modules (`node --no-maglev`). |

## What Is Implemented

1. **Strict RFC 8949 Deterministic (§4.2.1) & CTAP2 Canonical (§6) CBOR (`src/cbor.clv`):**
   - Rejects indefinite-length items and stray `0xff` break codes.
   - Rejects non-minimal integer/length encodings and non-canonical float encodings / NaNs.
   - Rejects **unsorted and duplicate map keys** (adjacent comparison over both RFC 8949 bytewise and CTAP2 length-first strict total orders).
   - Rejects invalid RFC 3629 UTF-8 in text strings, reserved additional info (`28..30`), invalid simple values (`< 32` with `ai = 24`), depth `> 32`, truncation, and trailing garbage.
   - Includes minimal canonical CBOR encoder and zero-copy integer/text map lookup.
2. **COSE_Key & COSE_Sign1 (`src/cose.clv`, RFC 9052 / 9053):**
   - Verifies ES256 (ECDSA P-256 + SHA-256) and EdDSA (Ed25519), tagged (Tag 18) or untagged, embedded or detached payloads, with external AAD.
   - Zero-allocation streaming `Sig_structure` hashing into SHA-256 / SHA-512.
   - Rejects duplicate keys in `COSE_Key` / headers, `alg`/`crit` in unprotected headers, unknown `crit` labels, private key `-4` in public `COSE_Key`, off-curve points, and algorithm/key-type confusion.
3. **Strict JWS / JWT (`src/jwt.clv`, `src/b64url.clv`, `src/json.clv`, `src/hmac.clv`, RFC 7515 / 7519):**
   - Strict canonical unpadded Base64url rejecting `'='` padding, non-alphabet characters, `len % 4 == 1`, and non-zero trailing bits.
   - Strict RFC 8259 JSON object parser rejecting semantic duplicate keys (after `\uXXXX` unescaping) in both header and payload.
   - Explicitly rejects `alg: "none"` (all case and JSON-escape variants), unknown `crit`, `b64: false`, and algorithm/key confusion.
   - Verifies **HS256** (constant-time `Secret<..>` HMAC-SHA256), **ES256** (P-256), and **EdDSA** (Ed25519), enforcing `exp`, `nbf`, `iat`, `iss`, and `aud` (string or array).
4. **WebAuthn / FIDO2 Level 2 & 3 (`src/webauthn.clv`):**
   - Parses and validates `authenticatorData` (`rpIdHash`, bitflags, `signCount`, optional `AT` attested credential data with CTAP2 `COSE_Key`, optional `ED` CBOR extensions, no trailing bytes).
   - Enforces `UP`, optional `UV`, `BS ⇒ BE` backup-state invariant, reserved bit rejection, `rpIdHash == SHA-256(rpId)`, sign-count monotonicity, `clientDataJSON` (`type`, canonical Base64url `challenge`, `origin`, `crossOrigin`, zero duplicate keys), and ES256 (strict ASN.1 DER) / EdDSA signature verification.

## Performance Highlights

11-round alternating paired benchmarks (`-O3 -mcpu=native` vs `-C target-cpu=native` fat-LTO Rust); see [BENCHMARKS.md](BENCHMARKS.md) for full details and WebAssembly results:

- **CBOR Validate (200 B):** **0.113 us** (`6.46x` vs `ciborium 0.2.2`, `2.22x` vs zero-alloc `ciborium-ll 0.2.2`)
- **COSE_Sign1 ES256 / EdDSA:** **35.6 us** (`3.81x` vs `coset` + `p256`) / **18.7 us** (`1.23x` vs `coset` + `ed25519-dalek`)
- **JWT HS256 / ES256 / EdDSA:** **1.62 us** (`1.07x`) / **35.4 us** (`3.90x`) / **17.1 us** (`1.21x`) vs `jsonwebtoken 10.4.0`
- **WebAuthn Assertion ES256 / EdDSA:** **35.0 us** (`3.84x`) / **18.7 us** (`1.20x`) vs Rust

## Running Verification & Benchmarks

```bash
./tests/run.sh        # Full gate: proofs, Lean audit, secrets, 0-trap C/Wasm, RFC vectors, 205k ASan/UBSan fuzz, Wasm --no-maglev, dist/ check
./bench/run.sh 11     # 11-round paired native & WebAssembly benchmarks
./tools/dist.sh       # Regenerate dist/clever_auth.{c,h,wasm,llvm.wasm}
```
