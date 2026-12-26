# clever-pq (Go)

A cgo binding for **clever-pq**: formally verified, constant-time FIPS 205 **SLH-DSA** (all 12
parameter sets), FIPS 203 **ML-KEM** (768/1024) and FIPS 204 **ML-DSA** (44/65/87).

cgo links `libclv_pq.a`, compiled straight from LLVM IR, from `lib/<target>/` in this directory.
In a repository checkout, `make lib` builds it with `../../tools/ffi.sh` (which needs `clever`,
LLVM's `opt`, `llc` and `llvm-ar`, and Python 3) and copies it there.

```go
import cleverpq "github.com/cleverlang/clever-pq/bindings/go"

p := cleverpq.SlhDsaSHA2_128f                 // or cleverpq.ParseSlhDsaParam("SLH-DSA-SHA2-128f")
pk, sk, err := p.GenerateKey(nil)             // nil = crypto/rand.Reader
sig, err := p.Sign(sk, msg, ctx, nil)         // nil opts = hedged with crypto/rand
ok := p.Verify(pk, msg, ctx, sig)

p.Sign(sk, msg, ctx, &cleverpq.SignerOpts{Deterministic: true})   // opt_rand = PK.seed
p.Sign(sk, msg, ctx, &cleverpq.SignerOpts{Randomness: addrnd})    // explicit opt_rand
p.SignHardened(sk, msg, ctx, nil)             // fault-checked; errors.Is(err, ErrFaultDetected)
sig, err = p.SignPrehash(sk, msg, ctx, cleverpq.PreHashSHA2_256, nil)
ok = p.VerifyPrehash(pk, msg, ctx, cleverpq.PreHashSHA2_256, sig)
p.SignInternal(sk, msg, nil); p.VerifyInternal(pk, msg, sig)
p.KeygenInternal(skSeed, skPrf, pkSeed)

ek, dk, _ := cleverpq.MlKem768.GenerateKey(nil)
ct, ss, _ := cleverpq.MlKem768.Encapsulate(ek, nil)
ss2, _ := cleverpq.MlKem768.Decapsulate(dk, ct)

pk, sk, _ = cleverpq.MlDsa65.GenerateKey(nil)
sig, _ = cleverpq.MlDsa65.Sign(sk, msg, ctx, nil)
```

- Every length is checked in Go before the cgo call.
- `Verify*` returns `false` for any malformed input, including wrong-length signatures and
  contexts over 255 bytes.
- `nil` and empty slices are valid empty messages and contexts.
- Errors wrap the sentinels `ErrInvalidLength`, `ErrContextTooLong`, `ErrFaultDetected`,
  `ErrSigningFailed`, `ErrInvalidKey` and `ErrUnknownName`, so test them with `errors.Is`.
- All functions are safe for concurrent use.

## Choosing the library

| | |
|---|---|
| default | `../../out/ffi/pq/lib/<target>/libclv_pq.a` |
| `make test CLEVER_PQ_LIB=path/to/libclv_pq.a` | link and test another build |
| build tags `clever_pq_no_slhdsa`, `clever_pq_no_mlkem`, `clever_pq_no_mldsa` | compile out families the library does not export |

The Makefile reads the matching header (`CLEVER_PQ_H`, default: `../../include/clever_pq.h`) and picks
the right build tags automatically.

The Go build cache does not track the library. The Makefile works around this by adding its
checksum to `CGO_CFLAGS` and running tests with `-count=1`. Without make, run `go clean -cache`
after the library changes.

## Testing

```sh
make test  # SLH-DSA, ML-KEM and ML-DSA
```

The tests cover all 12 SLH-DSA sets in parallel subtests:

- round trip and tamper rejection
- deterministic, hedged and hardened signing, including the corrupted-key fault path
- the internal interface and HashSLH-DSA
- empty and 255-byte contexts, and input validation
- ACVP: every keyGen and sigVer case, plus one sigGen case per test group, from
  `<repo>/tests/vectors` (override with `CLEVER_PQ_VECTORS`)

`python3 tools/ffi/ship.py crypto/pq` (from the repository root) builds the libraries of every
target for a standalone module.
