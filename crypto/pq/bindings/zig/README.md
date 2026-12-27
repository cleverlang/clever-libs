# clever-pq (Zig)

Native Zig package for **clever-pq** (FIPS 203 ML-KEM-768/1024, FIPS 204 ML-DSA-44/65/87, FIPS 205 SLH-DSA all 12 parameter sets + POSIX multi-threaded cached `SlhDsaSigner`). Links `libclv_pq.a`, compiled straight from LLVM IR; Zig's bundled C compiler builds only the pthread signer.

## Install

```sh
crypto/pq/tools/ffi.sh                      # builds the library: needs clever, LLVM and Python 3
zig fetch --save path/to/clever-libs/crypto/pq
```

Pass `-Dcore-lib=/abs/libclv_pq.a` to link another build.

In your `build.zig`:

```zig
const clever_pq = b.dependency("clever_pq", .{ .target = target, .optimize = optimize });
exe.root_module.addImport("clever_pq", clever_pq.module("clever_pq"));
```

## Quick Start

```zig
const pq = @import("clever_pq");

// FIPS 205 SLH-DSA (fault-hardened by default)
const kp = pq.SlhDsaSha2_128f.keygenInternal(&sk_seed, &sk_prf, &pk_seed);
const sig = try pq.SlhDsaSha2_128f.sign(&kp.sk, "hello", "ctx", &opt_rand);
const ok = pq.SlhDsaSha2_128f.verify(&kp.pk, "hello", "ctx", &sig);

// Multi-threaded, top-layer-cached Signer (POSIX)
var signer = try pq.SlhDsaSigner.init(.sha2_128f, &kp.sk, 4, 1);
defer signer.deinit();
var mt_sig: [pq.SlhDsaSha2_128f.sig_len]u8 = undefined;
_ = try signer.signInto("hello", "ctx", &opt_rand, &mt_sig);

// FIPS 203 ML-KEM-768
const kem = pq.MlKem768.keygenInternal(&d, &z);
const enc = pq.MlKem768.encapsInternal(&kem.ek, &m);
const ss = pq.MlKem768.decaps(&kem.dk, &enc.ct);

// FIPS 204 ML-DSA-65
const dsa = pq.MlDsa65.keygenInternal(&xi);
const dsa_sig = try pq.MlDsa65.sign(&dsa.sk, "hello", "ctx", null);
const dsa_ok = pq.MlDsa65.verify(&dsa.pk, "hello", "ctx", &dsa_sig);
```

## Build & Test

```sh
zig build test
zig build lib -Doptimize=ReleaseFast   # installs zig-out/lib/libclever_pq.a + headers
```
