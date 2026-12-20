# clever-pq (Go)

A cgo binding for **clever-pq**: formally verified, constant-time FIPS 205 **SLH-DSA** (all 12
parameter sets), FIPS 203 **ML-KEM** (768/1024) and FIPS 204 **ML-DSA** (44/65/87).

`clever_pq_impl.c` `#include`s the single-file C amalgamation `dist/clever_pq.c`, so cgo builds
it with the system C compiler at `-O3`. All you need is `go` with cgo enabled and a C compiler.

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

## Choosing the C source

| | |
|---|---|
| default | `<repo>/dist/clever_pq.c` |
| `make test CLEVER_PQ_C=path/to/source.c` | build and test against another source |
| `CGO_CFLAGS="'-DCLEVER_PQ_C=\"/abs/source.c\"'" go test ./...` | the same without make |
| build tags `clever_pq_no_slhdsa`, `clever_pq_no_mlkem`, `clever_pq_no_mldsa` | compile out families the source does not export |
| `make test CLEVER_PQ_NATIVE=1` | add `-mcpu=native` / `-march=native` |

The Makefile reads the matching header (`CLEVER_PQ_H`, default: the source with `.h`) and picks
the right build tags automatically.

The Go build cache does not track C files outside the package directory. The Makefile works
around this by adding a hash of the source to `CGO_CFLAGS` and running tests with `-count=1`.
Without make, run `go clean -cache` after `dist/clever_pq.c` changes.

## Testing

```sh
go test ./...  # SLH-DSA, ML-KEM and ML-DSA
```

The tests cover all 12 SLH-DSA sets in parallel subtests:

- round trip and tamper rejection
- deterministic, hedged and hardened signing, including the corrupted-key fault path
- the internal interface and HashSLH-DSA
- empty and 255-byte contexts, and input validation
- ACVP: every keyGen and sigVer case, plus one sigGen case per test group, from
  `<repo>/tests/vectors` (override with `CLEVER_PQ_VECTORS`)

For publishing as a standalone module, copy `dist/clever_pq.c` into the module directory (Go
module zips cannot reference `../../dist`) and point `clever_pq_impl.c` at the copy.
