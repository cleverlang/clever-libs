# clever-pq (Rust)

Safe Rust bindings for **clever-pq**: formally verified, constant-time FIPS 205 **SLH-DSA**
(all 12 parameter sets), FIPS 203 **ML-KEM** (768/1024) and FIPS 204 **ML-DSA** (44/65/87).

`build.rs` links `libclv_pq.a`, compiled straight from LLVM IR: no C source, C compiler or
bindgen. In a repository checkout `../../tools/ffi.sh` (or `make` in `crypto/pq`) builds it; that needs `clever`, LLVM's
`opt`, `llc` and `llvm-ar`, and Python 3.

```rust
use clever_pq::slh_dsa::{PreHash, SlhDsaParam};
use clever_pq::Randomness;

let p = SlhDsaParam::Sha2_128f;                 // or "SLH-DSA-SHA2-128f".parse()?
let (pk, sk) = p.keygen()?;                     // OS randomness; sk is wiped on drop
let sig = p.sign(&sk, b"msg", b"ctx", Randomness::Os)?;  // hedged (recommended)
assert!(p.verify(&pk, b"msg", b"ctx", &sig));

let det = p.sign(&sk, b"msg", b"", Randomness::Deterministic)?;     // opt_rand = PK.seed
let kat = p.sign(&sk, b"msg", b"", Randomness::Hedged(&[0u8; 16]))?; // explicit opt_rand
let hard = p.sign_hardened(&sk, b"msg", b"", Randomness::Os)?;       // fault-checked
let ph = p.sign_prehash(&sk, b"msg", b"", PreHash::Sha2_256, Randomness::Os)?;
assert!(p.verify_prehash(&pk, b"msg", b"", PreHash::Sha2_256, &ph));
# Ok::<(), clever_pq::Error>(())
```

| SLH-DSA method (on `SlhDsaParam`) | FIPS 205 |
|---|---|
| `keygen_internal(sk_seed, sk_prf, pk_seed)` / `keygen()` | Alg. 18 / 21 |
| `sign_internal(sk, msg, rnd)` / `verify_internal(pk, msg, sig)` | Alg. 19 / 20 |
| `sign(sk, msg, ctx, rnd)` / `verify(pk, msg, ctx, sig)` | Alg. 22 / 24 |
| `sign_hardened(sk, msg, ctx, rnd)` | Alg. 22, plus recompute-and-verify before release |
| `sign_prehash(sk, msg, ctx, ph, rnd)` / `verify_prehash(pk, msg, ctx, ph, sig)` | Alg. 23 / 25, all 12 `PreHash` functions |

ML-KEM (`clever_pq::ml_kem::MlKemParam`) provides `keygen`, `keygen_internal`, `encaps`,
`encaps_internal`, `decaps`, `check_encaps_key` and `check_decaps_key`. Encapsulation and
decapsulation run the FIPS 203 §7.2/§7.3 key checks first. ML-DSA
(`clever_pq::ml_dsa::MlDsaParam`) provides `keygen`, `keygen_internal`, `sign`, `sign_internal`,
`sign_mu`, `verify`, `verify_internal` and `verify_mu`.

**Prepared keys.** A key used for many operations can be expanded once, and later calls skip the
matrix sampling and hashing. Outputs are byte-identical to the plain calls.

| Prepare (validates the key) | Then |
|---|---|
| `MlKemParam::prepare_encaps_key(ek)` → `PreparedEncapsKey` | `encaps()`, `encaps_internal(m)` |
| `MlKemParam::prepare_decaps_key(dk)` → `PreparedDecapsKey` | `decaps(ct)`, `encaps_key()` |
| `MlDsaParam::prepare_public_key(pk)` → `PreparedPublicKey` | `verify(msg, ctx, sig)` |
| `MlDsaParam::prepare_secret_key(sk)` → `PreparedSecretKey` | `sign(msg, ctx, rnd)`, `public_key()` |

- **Validation.** `prepare_secret_key` recomputes `t = A·s1 + s2` and returns `Error::InvalidKey`
  unless the key's `t0` and `tr` match.
- **Wiping.** The secret caches are wiped on drop.
- **Not a wire format.** Prepared keys are in-memory caches for this build, so don't serialize them.

Every input length is checked before the FFI call; the library would trap on a violated
precondition. Signing returns `Result`. Verification returns `false` for any malformed input,
including wrong-length signatures (ACVP's `SIG ± 1` cases) and contexts over 255 bytes.

## Build configuration

| Variable | Meaning |
|---|---|
| `CLEVER_PQ_LIB` | the static library to link. Default: `lib/<target>/libclv_pq.a` in the crate, else `../../out/ffi/pq/lib/<target>/libclv_pq.a` |
| `CLEVER_PQ_H` | its header, scanned for the exported algorithm families. Default: `../../include/clever_pq.h` |

| Cargo feature (all on by default) | |
|---|---|
| `slh-dsa`, `ml-kem`, `ml-dsa` | one per algorithm family |
| `os-rng` | `keygen()` / `Randomness::Os` via `getrandom` |

A family's module (`clever_pq::slh_dsa`, `ml_kem`, `ml_dsa`) exists only if its feature is
enabled **and** the header exports it. An enabled but absent family is compiled out with a
`cargo:warning`; a partial family or no family at all is a build error. Targets:
macOS arm64, Linux x86-64 (x86-64-v3) and Linux arm64.

## Testing

The unified distribution enables all three algorithm families by default.

```sh
cargo test

# All SLH-DSA sigGen cases instead of one per test group and hash
CLEVER_PQ_ACVP_FULL=1 cargo test --release --test slhdsa acvp
```

ACVP vectors are read from `<repo>/tests/vectors`.
