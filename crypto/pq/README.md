# clever-pq

Post-quantum key encapsulation and signatures in pure CleverLang, targeting **0.5** (`feat/05-monorepo-ir` pre-release). The cryptographic implementation in `src/` contains **0 C sources and 0 `unsafe`**. The [API](src/api.clvr) uses fixed-size keys, caller-owned buffers and `Secret` types. Its 160 exports are marked `@noabort(strict)`. Generated C, bindings and test harnesses live outside the core.

| Family | Use | Implementation |
|---|---|---|
| ML-KEM (FIPS 203) | Encapsulation and decapsulation | [768 and 1024](src/mlkem/) |
| ML-DSA (FIPS 204) | Signing and verification | [44, 65 and 87](src/mldsa/) |
| SLH-DSA (FIPS 205) | Stateless hash-based signatures | [SHA-2 and SHAKE](src/slhdsa/) |

## Verify an ML-DSA-44 signature

Create a `demo/` directory next to `clever-pq/`. In `demo/clever.toml`:

```toml
[package]
name = "demo"

[deps]
pq = { path = "../clever-pq" }
```

In `demo/main.clvr`:

```clever
package demo
import pq.*

fun main(io: Io): U8 {
  val (out, err, inp, fs, clock, rng, net, args) = io
  val pk: Array<U8, 1312> = [0u8; 1312]
  val sig: Array<U8, 2420> = [0u8; 2420]
  if (pq_mldsa44_verify(pk, b"release", b"manifest", sig)) { return 1u8 }
  out.println(b"invalid signature rejected")
  0u8
}
```

From `demo/` on Apple Silicon macOS:

```sh
clever check main.clvr
clever c main.clvr --exe --llvm --cleverlibc --platform darwin-arm64 -o demo
./demo
```

This negative example prints `invalid signature rejected`. In an application, pass the trusted public key and the received signature in place of the zero-filled arrays. The message and context must match the signer’s bytes exactly. See [the verification vectors](tests/vectors/mldsa44_sigver.vec) for positive and negative cases.

## Integration

For the direct LLVM packages built by `python3 tools/ffi/ship.py crypto/pq`, see [target profiles and SHA-256 code generation](docs/llvm-ffi.md). The default Linux x86-64 build requires x86-64-v3.

Use a cryptographically secure randomness source for key generation and randomized operations. Prefer the public message-and-context APIs over internal primitives. For SLH-DSA signing, use the fault-hardened signing entry points. Prepared-key APIs amortize repeated key expansion for ML-KEM and ML-DSA.

For other languages see [C](include/clever_pq.h), [C++](bindings/cpp/README.md), [Rust](bindings/rust/README.md), [Python](bindings/python/README.md), [JS/Wasm](bindings/node/README.md), [Go](bindings/go/README.md), [Zig](bindings/zig/README.md), [Swift](bindings/swift/README.md), [Java](bindings/java/README.md), [Ruby](bindings/ruby/README.md) and [.NET](bindings/dotnet/README.md).

## Verification

**54 kernel-proven bit-vector laws**, with no failed proofs or vacuous guards. The laws cover arithmetic, encoding, hash operations and tree indexing. They do not constitute an end-to-end security proof, an audit of every binding or FIPS validation.

From the repository root, with `clever` and `lean` on `PATH`:

```sh
clever check src/api.clvr
proofs=$(mktemp -d)
for file in src/keccak/keccak.clvr src/mldsa/mldsa_arith.clvr src/mlkem/mlkem_arith.clvr \
            src/slhdsa/hash.clvr src/slhdsa/laws.clvr src/slhdsa/message.clvr \
            src/slhdsa/sha2.clvr src/slhdsa/slhdsa.clvr; do
  clever prove "$file" -o "$proofs/${file##*/}.json" || exit 1
  clever laws "$file" --vacuity -n 32 || exit 1
done
```

See the independent [Lean proofs](proofs/), [NIST ACVP vector provenance](tests/vectors/README.md) and [verification harness](tests/run.sh) for additional checks.

## Performance

The [published benchmark report](BENCHMARKS.md) records a **3.74×** geometric mean speedup over OpenSSL 4.1.0 across 15 ML-KEM and ML-DSA operations on Apple M5 Max. This is a historical result for those builds and operations, not a timing for the native example above. [Raw logs](bench/results/).

## License

[Apache License 2.0 with LLVM Exceptions](LICENSE) (`Apache-2.0 WITH LLVM-exception`).

See [NOTICE](NOTICE) for attribution and third-party materials.
