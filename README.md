# clever-png

A PNG (ISO/IEC 15948) decoder and encoder and a DEFLATE/zlib (RFC 1951/1950) inflater and
deflater, written in [Clever](../cleverlang) with no `unsafe`. It compiles to one C file
with a C ABI and to WebAssembly 2.0, through LLVM or Clever's verified direct emitter.

- **Total on untrusted input.** All 17 exports are `@noabort(strict)`: no trap site, no
  allocation, no stack check, no host call, checked on every build. Buffers come from the
  caller, sized by functions of the input.
- **libpng's pixels.** Decoding matches libpng 1.6.59 byte for byte in two formats:
  - the stored layout (libpng's default output);
  - RGBA8 (`png_set_expand` + `strip_16` + `gray_to_rgb` + `add_alpha`).

  This holds on 1,688 generated PNGs (every color type, bit depth, filter, interlace, IDAT
  split, tRNS/PLTE case and window size) and 19,999 of 20,000 real PNGs from macOS and its
  applications (the other one has 97 KB after IEND, which Clever rejects: a strict rule).
- **Strict.** Clever also rejects what the specifications forbid but libpng tolerates: bad
  ancillary CRCs, misordered or invalid chunks, out-of-range palette indices, and a zlib
  stream that is invalid, too long or carries a bad Adler-32 after the last row
  (docs/DESIGN.md, "Strict rules").
- **Differentially fuzzed.** 260,000 runs under ASan/UBSan with no failure:
  - mutated PNGs against libpng, where every Clever-only rejection must be a strict rule;
  - mutated zlib and raw DEFLATE streams against zlib;
  - random images through the encoder and back through libpng.
- **Proven laws.** 21 laws are proven by the Clever kernel and 1 is tested (`crc_seg_shift`):
  Paeth (both the scalar and the 8-bit vector form equal the specification), the vector
  Average, Adler-32's overflow bounds, the CRC tables, Huffman canonical order and 1–3
  literal table packing, the RFC 1951 tables, the overflow-safe image geometry, and Adam7
  coverage.
- **Speed.** BENCHMARKS.md compares against libpng 1.6.59 + zlib 1.2.12, the Rust `png`
  crate, `flate2` and `fdeflate`, and the two wasm routes, with every win and loss.
  - **Decode (Round 5, Apple M5 Max):**
    - faster than libpng on all 16 images: 1.43–6.04×, median 2.23× (Round 4: 1.77×;
      Round 1: 1.13×, with 4 losses);
    - against Rust `png` 0.18.1 (`fdeflate`, which skips the Adler-32 check): 15 faster
      (1.05–2.61×), 0 ties, 1 slower (`BS220_Stickers_StepTwo.png` 0.92×); median 1.18×
      (Round 4: 7W/2T/7L, median 1.02×).
  - **Encode (Round 5):**
    - level 1 is 1.47–5.59× libpng (all 14 images);
    - level 6 is 1.06–4.02× libpng (all 14 images, including 3.50–3.87× on photographs and
      the icon) and 0.99–1.72× Rust `png` Balanced (12 faster, 2 ties, 0 slower).

## Layout

| Path | What |
|---|---|
| `src/` | the Clever package `png` (`clever.toml`); docs/DESIGN.md has the module table. The exports: `src/api.clvr` |
| `tests/` | the gate (`tests/run.sh`), the corpus generator, the C harnesses (libpng/zlib comparisons, fuzzer), the wasm check, the trust-surface lock (`tests/unit/clever.lock`) |
| `bench/` | the benchmark images (`bench/corpus.c`), the in-process benchmarks (`bench/run.sh`), the Rust comparison library (`bench/rust`), the wasm benchmark |
| `tools/` | `clever.sh` (which compiler), `heavy.sh` (the host lock), `prove.sh` (a memory ceiling), `sites.py` (C and wasm trap sites by source line), `wasm_traps.py` (reachable wasm trap check), `dist.sh` |
| `dist/` | the drop-in files: `clever_png.c`, `clever_png.h`, `clever_png.wasm` (`tools/dist.sh`; the gate checks they are current) |

## Use from C

Copy `dist/clever_png.c` and `dist/clever_png.h` into your project. They are one
translation unit with no dependencies.

```c
#include "clever_png.h"

/* decode: the stored layout (fmt 0) or RGBA8 (fmt 1) */
uint8_t info[64];                                   /* width, height, depth, color type, */
if (clever_png_is_error(clever_png_info(src, n, info, 64))) { /* not a PNG */ }  /* interlace, RAW size, RGBA8 size, ws size */
uint64_t ws_size = clever_png_decode_ws_size(src, n, 1);
uint64_t r = clever_png_decode(dst, dst_len, src, n, 1, ws, ws_size);
if (clever_png_is_error(r)) { uint64_t code = clever_png_error_code(r); }

/* encode an image in the stored layout (pal: RGBA entries for color type 3, else empty) */
uint64_t cap = clever_png_encode_bound(w, h, ct, depth, npal);
uint64_t ews = clever_png_encode_ws_size(w, h, ct, depth);
uint64_t size = clever_png_encode(out, cap, px, px_len, w, h, ct, depth, pal, npal * 4, 6, ews_buf, ews);
```

| Export | What |
|---|---|
| `clever_png_info(src, n, info, 64)` | width, height, bit depth, color type, interlace, RAW size, RGBA8 size, workspace size (little-endian U64s) |
| `clever_png_decode_ws_size(src, n, fmt)` | workspace bytes for decoding `src` in `fmt` |
| `clever_png_decode(dst, .., src, .., fmt, ws, ..)` | decode: the bytes written, or an error |
| `clever_png_encode_ws_size(w, h, ct, d)`, `clever_png_encode_bound(w, h, ct, d, npal)` | workspace bytes; the most a PNG of the image takes |
| `clever_png_encode(dst, .., px, .., w, h, ct, d, pal, .., level, ws, ..)` | encode at level 0..9 (zlib's; libpng's filter heuristic): the PNG's size, or an error |
| `clever_zlib_decompress(dst, .., src, .., ws, ..)`, `clever_deflate_decompress` | one-shot zlib / raw DEFLATE inflate (`clever_inflate_ws_size()` bytes of workspace) |
| `clever_zlib_compress(dst, .., src, .., level, ws, ..)`, `clever_deflate_compress` | zlib / raw DEFLATE at level 0..9 (`clever_deflate_ws_size()`, `clever_deflate_bound(n)`) |
| `clever_png_crc32(crc, buf, n)`, `clever_png_adler32(adler, buf, n)` | zlib's crc32 / adler32 |
| `clever_png_is_error(r)`, `clever_png_error_code(r)` | results: a value, or an error encoded as `(uint64_t)-code` |

**Error codes** (`src/errors.clvr`):

| Codes | Meaning |
|---|---|
| 1, 2, 3 | destination too small, workspace too small, argument out of range |
| 10–26 | zlib header, preset dictionary, block type, stored length, too many codes, invalid code length / literal / distance codes, invalid symbols, distance too far, window, truncated, Adler-32, trailing bytes |
| 40–54 | signature, chunk truncated, chunk length, CRC, chunk type, IHDR, chunk order, PLTE, tRNS, no IDAT, no IEND / data after it, image data size, filter type, palette index, too large |

A decode destination is written only within its length. Bytes past the decoded size may
change (the inflater's copies overrun into room it keeps). Not supported: APNG frames
(only the default image is decoded), interlaced encoding, and streaming.

## Build

```sh
tools/clever.sh c src/api.clvr --require-noabort -o png.c     # C
tools/clever.sh header src/api.clvr -o png.h
tools/clever.sh wasm src/api.clvr --direct --require-noabort -o png.wasm  # or without --direct: LLVM
tools/dist.sh                                                  # dist/: all three
```

`tools/clever.sh` runs `$CLEVER_BIN` if set, else `clever` from `PATH`, else
`../cleverlang/.lake/build/bin/clever`. Since Round 4 the sources need a compiler with the
`udotU8` intrinsic: cleverlang `caac42cb` (`feat/noabort-fact-engine`) or later. `dist/` and
`tests/unit/clever.lock` were made with that build. `clever prove` needs the Lean toolchain pinned in
`lean-toolchain` (elan).

## Tests

`tests/run.sh` is the gate: a few minutes once proofs are cached. `--full` uses larger
inputs and the 260,000-run fuzzing campaign.

1. **Obligations.**
   - Every law is proven, or listed in `tests/tested_laws.txt` and passing `clever test`.
   - The 17 `@noabort(strict)` lines are exactly `tests/noabort.expect`.
   - `--require-noabort` builds, and `tools/sites.py` finds no trap site.
2. **Checksums** agree with zlib's crc32 and adler32 at every length and offset.
3. **Inflate**: zlib's streams at levels 0–9 with every strategy, raw and zlib-wrapped,
   decode exactly and fail when the destination is one byte short.
4. **Deflate**: every level's output decodes through zlib and Clever, fits the bound, fails
   one byte short, and does not depend on the workspace's contents.
5. **PNG decoding**: the corpus (`tests/corpus.py`) and the benchmark images match libpng
   byte for byte in both formats, natively and under ASan/UBSan. Exact destination and
   workspace sizes work, and one byte less fails.
6. **PNG encoding**: every image re-encoded at levels 0, 1, 6 and 9 decodes to the same
   pixels and palette through libpng and through Clever.
7. **Differential fuzzing** under ASan/UBSan (`tests/c/dfuzz.c`).
8. **Wasm**: both routes decode as libpng does and encode byte for byte as native C.
9. **Pins**: `dist/` regenerates byte for byte, and `tests/unit/clever.lock` is current.

Expected outputs never come from the code under test. They are libpng's, zlib's, and the
inputs themselves.
