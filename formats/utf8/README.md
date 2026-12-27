# clever-utf8

SIMD Unicode and Base64 in [Clever](../cleverlang): UTF-8 validation, UTF-8 ↔ UTF-16LE,
UTF-8 ↔ UTF-32, Latin-1 ↔ UTF-8, and RFC 4648 Base64 (standard and URL-safe, padded and
unpadded, strict). It ships as one C file and one Wasm module.

- **Every export is `@noabort(strict)`, proven.** The source has no `unsafe`, and the
  optimized C and both Wasm builds keep **0 trap sites**. A too-small output buffer is an
  error result, never a crash.
- **Zero allocation.** Every output goes into a buffer the caller passes in.
- **Results compare field by field with simdutf.** Errors use simdutf's `error_code`
  numbering and its positions.
- **25 laws proven by the Clever kernel** (`clever prove`, `proof by bv`, LRAT-checked, no
  `sorry`):
  - RFC 3629: byte ranges, overlongs, surrogates, the U+10FFFF limit, and the scalar
    decoder's agreement with the grammar.
  - The Keiser–Lemire lane function.
  - UTF-16 surrogate split and join.
  - RFC 4648 alphabet bijectivity and the vector lane tables.
  - The Base64 encoded-length formula (for n below 2^32).
- **Tested, not proven:** the vector loops themselves, by:
  - 11 laws run in the interpreter;
  - 133.8 million exhaustive checks against simdutf and the `base64` crate;
  - differential tests against simdutf 9.4.0, simdutf8, `base64` and `base64-simd` plus
    an independent model, under ASan/UBSan and in both Wasm builds.

Most vector code uses only primitives that `clever wasm --direct` keeps as SIMD128, so one source
serves C and both Wasm routes. Where a target gains from other vectors, `targets/x86` (AVX2) and
`targets/wasm` hold a file that replaces the one of the same name in `src`. All of it has no
`unsafe` and is under the same proofs, laws and differential tests.

See [docs/DESIGN.md](docs/DESIGN.md) for the interface, the policies and the proven/tested
split, and [BENCHMARKS.md](BENCHMARKS.md) for every win, tie and loss.

## Use

```c
#include "clever_utf8.h"   /* include/ */

uint64_t r = clever_utf8_validate(buf, len);
if (clever_utf8_is_error(r))
    printf("error %llu at byte %llu\n", clever_utf8_error_code(r), clever_utf8_error_pos(r));

uint16_t out[1024];   /* UTF-8 -> UTF-16 never needs more units than input bytes */
r = clever_utf8_to_utf16le(out, 1024, buf, len);   /* units written, or an error */

uint8_t b64[clever_base64_encoded_len(n, 0)];
clever_base64_encode(b64, sizeof b64, data, n, 0); /* 0 std, 1 url, 2 std no pad, 3 url pad */
```

Link the library `python3 tools/ffi/ship.py formats/utf8` builds straight from LLVM IR (from the
repository root), or use the Python, Rust, JavaScript, Java and Go wrappers in [`bindings/`](bindings/).
The C route is `tools/dist.sh`, then `cc -O3 -c out/dist/clever_utf8.c`. That C uses NEON on AArch64
(what most tests and benchmarks run), AVX2 on x86-64 when the compiler targets it (`-mavx2`,
`-march=x86-64-v3`), else SSSE3, and portable code elsewhere. The choice is made at compile time.
The gate runs the AVX2 source's differential tests and laws on this host (its vectors as portable
C) and only smoke-tests the x86-64 (Rosetta 2) and `-DCLEVER_NO_HW` builds. `out/dist/clever_utf8.wasm` comes from
`clever wasm --direct` with SIMD128 kept.

## Layout

| Path | What |
|---|---|
| `src/api.clvr` | the exports |
| `src/scalar.clvr` | the scalar reference: decoders, encoders, error rules |
| `src/validate.clvr`, `src/validate8.clvr`, `src/validate16.clvr` | validation of UTF-8 (Keiser–Lemire), and of UTF-16 and UTF-32 |
| `src/length.clvr` | the length functions |
| `src/compact.clvr`, `src/transcode.clvr`, `src/encode.clvr`, `src/ascii.clvr`, `src/mask.clvr`, `src/tables.clvr` | the vector transcoders and their compaction tables |
| `src/base64.clvr`, `src/b64block.clvr` | Base64 |
| `targets/x86/`, `targets/wasm/` | files that replace those of `src/` for that target |
| `src/laws.clvr` | proven laws; `src/tested.clvr`: tested laws |
| `tests/run.sh` | the gate (`--full`: 210,000 differential cases plus the full exhaustive run) |
| `bench/` | native (`bench/run.sh`) and Wasm (`bench/wasm/run.sh`) benchmarks |

## Rebuild

`tools/fetch_deps.sh` fetches simdutf 9.4.0 (tests only) and pins the compiler. Then
`tests/run.sh` runs the gate and `tools/dist.sh` regenerates `include/` and builds the C and Wasm into `out/dist/`.
