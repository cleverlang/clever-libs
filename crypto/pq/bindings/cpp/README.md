# clever-pq C++20 Binding

Header-only C++20 wrapper (`clever_pq.hpp`) over `dist/clever_pq.c` and `bindings/c/clever_pq_signer.c`.

## Quick start (CMake FetchContent)

```cmake
include(FetchContent)
FetchContent_Declare(clever_pq
  GIT_REPOSITORY https://github.com/cleverlang/clever-pq.git
  GIT_TAG        main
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
