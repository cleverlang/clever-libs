# clever-pq (Ruby)

Native Ruby C extension for **clever-pq** (FIPS 203 ML-KEM, FIPS 204 ML-DSA, FIPS 205 SLH-DSA all 12 parameter sets + multi-threaded cached `SLHDSASigner`). Releases Ruby's GVL during SLH-DSA signing and verification.

## Build & Test

```sh
tools/ffi.sh   # libclv_pq.a, straight from LLVM IR
cd bindings/ruby
ruby -C ext/clever_pq extconf.rb && make -C ext/clever_pq
ruby -Ilib:ext test/test_clever_pq.rb
```

## Quick Start

```ruby
require "clever_pq"

# SLH-DSA (fault-hardened by default, GVL-free)
slh = CleverPQ::SLHDSA::SHA2_128F
pk, sk = slh.keygen
sig = slh.sign(sk, "hello", ctx: "app")
ok = slh.verify(pk, "hello", sig, ctx: "app")

# Multi-threaded cached Signer (4 threads, 1 cached top layer)
signer = slh.signer(sk, threads: 4, cached_layers: 1)
mt_sig = signer.sign("hello", ctx: "app")
signer.close

# ML-KEM-768
ek, dk = CleverPQ::MLKEM768.keygen
ct, ss1 = CleverPQ::MLKEM768.encaps(ek)
ss2 = CleverPQ::MLKEM768.decaps(dk, ct)

# ML-DSA-65
pk, sk = CleverPQ::MLDSA65.keygen
sig = CleverPQ::MLDSA65.sign(sk, "hello")
ok = CleverPQ::MLDSA65.verify(pk, "hello", sig)
```
