# clever-pq (Swift)

Swift Package for **clever-pq** (FIPS 203 ML-KEM, FIPS 204 ML-DSA, FIPS 205 SLH-DSA all 12 sets + multi-threaded cached `SLHDSASigner`). Links `libclv_pq.a`, compiled straight from LLVM IR, on macOS arm64 and Linux.

## Install

Add to `Package.swift`:

```swift
dependencies: [
    .package(path: "path/to/clever-libs/crypto/pq"),
]
```

Run `crypto/pq/tools/ffi.sh` once first: it builds the library (it needs `clever`, LLVM's `opt`,
`llc` and `llvm-ar`, and Python 3). The package passes it to the linker by path, which SwiftPM allows
for local packages only.

And add `"CleverPQ"` to your target's dependencies.

## Quick Start

```swift
import CleverPQ

// SLH-DSA (fault-hardened by default)
let kp = try SLHDSAParameterSet.sha2_128f.generateKeyPair()
let sig = try SLHDSAParameterSet.sha2_128f.sign(secretKey: kp.secretKey, message: Array("hello".utf8))
let ok = SLHDSAParameterSet.sha2_128f.verify(publicKey: kp.publicKey, message: Array("hello".utf8), signature: sig)

// Multi-threaded cached Signer (4 threads, 1 cached top layer)
let signer = try SLHDSASigner(parameterSet: .sha2_128f, secretKey: kp.secretKey, threads: 4, cachedLayers: 1)
let mtSig = try signer.sign(message: Array("hello".utf8))

// ML-KEM-768
let kem = try MLKEMParameterSet.mlkem768.generateKeyPair()
let enc = try MLKEMParameterSet.mlkem768.encapsulate(ek: kem.ek)
let ss = try MLKEMParameterSet.mlkem768.decapsulate(dk: kem.dk, ciphertext: enc.ciphertext)

// ML-DSA-65
let dsa = try MLDSAParameterSet.mldsa65.generateKeyPair()
let dsaSig = try MLDSAParameterSet.mldsa65.sign(secretKey: dsa.secretKey, message: Array("hello".utf8))
```

## Test

```sh
swift test -c release
```
