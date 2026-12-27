# clever-pq (.NET / C#)

Zero-NuGet-dependency P/Invoke binding for **clever-pq** (FIPS 203 ML-KEM, FIPS 204 ML-DSA, FIPS 205 SLH-DSA all 12 sets + `IDisposable` multi-threaded cached `SlhDsaSigner`).

## Build Native Library & Run Tests

```sh
# From repository root:
make shared
# Linux:
LD_LIBRARY_PATH=$PWD/out/lib dotnet run --project bindings/dotnet/tests/CleverPq.Tests
# macOS:
DYLD_LIBRARY_PATH=$PWD/out/lib dotnet run --project bindings/dotnet/tests/CleverPq.Tests
```

On Windows, build `clever_pq.dll` via CMake from the generated C (there is no Direct LLVM target for Windows yet: run `tools/dist.sh` on another host, then `cmake -S . -B build -DCLEVER_PQ_C=clever_pq.c && cmake --build build --config Release --target clever_pq_shared`) and place `clever_pq.dll` next to your executable.

## Quick Start

```csharp
using CleverPq;

var (pk, sk) = SlhDsa.GenerateKeyPair(SlhDsaSet.Sha2_128f);
byte[] sig = SlhDsa.Sign(SlhDsaSet.Sha2_128f, sk, msg, ctx);
bool ok = SlhDsa.Verify(SlhDsaSet.Sha2_128f, pk, msg, sig, ctx);

using var signer = new SlhDsaSigner(SlhDsaSet.Sha2_128f, sk, threads: 4, cachedLayers: 1);
byte[] mtSig = signer.Sign(msg, ctx);
```
