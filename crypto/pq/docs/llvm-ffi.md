# Direct LLVM builds of clever-pq

Run `KEEP_IR=1 python3 tools/ffi/ship.py crypto/pq` at the repository root
to keep the IR, optimized bitcode and object alongside each library.
The [packager](../../../tools/ffi/README.md) applies [ffi.toml](../ffi.toml)
in a temporary source tree for each target.

## Choosing a profile

| `PQ_SLH_PROFILE` | SLH-DSA implementation |
|---|---|
| 0 | Apple M5 stream-major kernels, including parallel SHA-256 WOTS+ chains |
| 1 | Zen 5 wide kernels, used by the C build under its AVX-512 and SHA-NI feature guard |
| 2 | Portable SIMD128 kernels, including transposed SHA-256 for machines without SHA instructions |

`PQ_WIDE_SIMD` independently selects wide or narrow ML-KEM and ML-DSA
arithmetic, sampling and matrix expansion. It does not detect CPU features.
The FFI builds use profile 2 and narrow SIMD on all current targets.
The x86-64-v3 build does not assume AVX-512 or SHA-NI.

On the tested Clever compiler (`feat/04-ready`, `b132e0f9`, reporting
`0.3.0`), the direct LLVM backend lowers the SHA-256 prelude functions
to their portable bodies. Even `llc -mattr=+sha2` produced no
`sha256h`, `sha256h2`, `sha256su0` or `sha256su1` instructions on Darwin.
The separate C backend has ARM intrinsics for these operations.
[tools/dist.sh](../tools/dist.sh) disables `PQ_OUTLINE_SHA256` to preserve
inline hardware calls in generated C. Both Wasm routes also leave it off.

## Tracing the inlining

At clever-libs revision `6cb9340`, `app.f479` was `sha256Rounds4` and
`app.f480` was `sha256Sched4` from the compiler's `Clever/Prelude/hw.clvr`.
To reproduce the mapping, take `clever flow src/api.clvr --target c`,
keep only functions reachable from exports in their original order, and
number from zero as the LLVM emitter does. The baseline has 486 live
functions. Check the calls against the unoptimized `.ll`. These numbers
change with the source, compiler and profile.

| Baseline caller | Source | Round calls | Schedule calls |
|---|---|---:|---:|
| `app.f370` | [SlhJobSha256X4](../src/slhdsa/jobs.clvr) instantiating [SlhM5Sha256(4, 16).wotsLeaves](../src/slhdsa/m5_sha256.clvr) | 163 | 132 |
| `app.f373` | [SlhM5Sha256X8.wotsLeaves](../src/slhdsa/m5_sha256.clvr) with 8 streams and 16-byte digests | 154 | 134 |
| `app.f441` | [slhSha256WotsEndpoints4](../src/slhdsa/sha2.clvr) through `slhSha256Derive4` and `slhSha256Packed4` | 168 | 120 |

The compiler owns the `@hw` definitions. The two [local wrappers](../src/slhdsa/sha256_rounds.clvr)
use `@cold` to obtain LLVM `noinline` for each portable body. The decision
is a compile-time constant. All state and schedule parameters and results
remain `Secret<Vec<U32, 4>>`.

## Shared library code size

These are bytes from `llvm-size -A` with LLVM 23.1.5, counting the linked
`.text` or Mach-O `__text`. The second column of measurements holds profile 0,
wide SIMD, the baseline CPU and the linker options fixed to isolate outlining.
The last two columns use the packaging defaults and `--size`, respectively.

| Target | Baseline O3 | Outlining only, O3 | Packaged O3 | Packaged O2 + optsize |
|---|---:|---:|---:|---:|
| Darwin ARM64 | 1,413,036 | 848,148 | 649,452 | 408,272 |
| Linux x86-64 | 2,219,206 | 1,423,163 | 897,504 | 573,877 |

For an object-level comparison include every `.text.*` section. With the
original Linux flags, outlining moved 161,483 bytes to `.text.unlikely.`.
The linked measurement includes that code and alignment padding.
