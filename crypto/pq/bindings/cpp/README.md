# clever-pq C++20 Binding

Header-only C++20 wrapper (`clever_pq.hpp`) over the clever-pq library (`include/clever_pq.h`, compiled straight from LLVM IR) and the pthread signer (`bindings/c/clever_pq_signer.c`).

Both builds below run `tools/ffi.sh`, which needs `clever`, LLVM's `opt`, `llc` and `llvm-ar`, and Python 3. Set `CLEVER_PQ_CORE_LIB` (CMake) or `CORE_LIB` (make) to link a prebuilt `libclv_pq.a` instead.

## Quick start (CMake FetchContent)

```cmake
include(FetchContent)
FetchContent_Declare(clever_pq
  SOURCE_DIR /path/to/clever-libs/crypto/pq
)
FetchContent_MakeAvailable(clever_pq)
target_link_libraries(my_app PRIVATE clever_pq::cpp)
```

Or with `make`:

```sh
make && make test-cpp
```

## Example

```cpp
#include "clever_pq.hpp"

using Scheme = clever_pq::slhdsa::Sha2_128f;
auto kp = Scheme::keygen_internal(sk_seed, sk_prf, pk_seed);
auto sig = Scheme::sign(kp.sk, msg); // fault-hardened
assert(Scheme::verify(kp.pk, msg, sig));

clever_pq::slhdsa::Signer<Scheme> signer(kp.sk, /*threads=*/4, /*cached_layers=*/1);
auto fast_sig = signer.sign(msg);
```
