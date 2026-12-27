# clever-pq (Java / Kotlin)

Zero-dependency JNI binding for **clever-pq** (FIPS 203 ML-KEM, FIPS 204 ML-DSA, FIPS 205 SLH-DSA all 12 parameter sets + `AutoCloseable` multi-threaded cached `SlhDsaSigner`).

## Build & Test

```sh
cd bindings/java
make test      # builds libclv_pq.a with ../../tools/ffi.sh if needed
```

## Quick Start (Java)

```java
import dev.cleverlang.pq.CleverPq;

var kp = CleverPq.SlhDsaSet.SHA2_128F.generateKeyPair();
byte[] sig = CleverPq.SlhDsaSet.SHA2_128F.sign(kp.secretKey(), msg, ctx, false);
boolean ok = CleverPq.SlhDsaSet.SHA2_128F.verify(kp.publicKey(), msg, ctx, sig);

try (var signer = CleverPq.SlhDsaSet.SHA2_128F.newSigner(kp.secretKey(), 4, 1)) {
    byte[] mtSig = signer.sign(msg, ctx, false);
}
```

## Quick Start (Kotlin)

```kotlin
import dev.cleverlang.pq.CleverPq

val kp = CleverPq.SlhDsaSet.SHA2_128F.generateKeyPair()
val sig = CleverPq.SlhDsaSet.SHA2_128F.sign(kp.secretKey(), msg, ctx, false)
val ok = CleverPq.SlhDsaSet.SHA2_128F.verify(kp.publicKey(), msg, ctx, sig)
```
