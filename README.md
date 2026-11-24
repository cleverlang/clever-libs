# clever-jpeg

A JPEG decoder (baseline, extended-sequential and progressive Huffman; ISO/IEC 10918-1,
JFIF) and a baseline encoder, written in [Clever](../cleverlang) with no `unsafe`:

- **Memory-safe and total.** Every export is `@noabort(strict)`: the compiler proves that
  no bounds, overflow, shift or division check is left in the code, on the C target and on
  the wasm target. No allocation: buffers and a workspace come from the caller.
- **Bit-exact with libjpeg-turbo.** On every stream it accepts, the decoder writes exactly
  the bytes libjpeg-turbo 3.2.1 writes with its default settings (accurate integer IDCT,
  fancy upsampling) on arm64. For the same pixels and settings the encoder writes exactly
  the file libjpeg-turbo writes. So the tests compare bytes, with no tolerance.
- **Strict.** libjpeg-turbo recovers from damaged streams with a warning; clever-jpeg
  rejects them (docs/DESIGN.md, "Strict rules").
- **Drop-in.** `dist/clever_jpeg.c` + `dist/clever_jpeg.h` (one C file, no dependencies,
  NEON through vector extensions), `dist/clever_jpeg.wasm` (LLVM, SIMD128) and
  `dist/clever_jpeg.direct.wasm` (Clever's own Wasm emitter, scalar).

Speed against libjpeg-turbo's NEON code and Rust's zune-jpeg and jpeg-decoder on an Apple
M5 Max is in [BENCHMARKS.md](BENCHMARKS.md), wins and losses alike.

## API

```c
#include "clever_jpeg.h"

// decoding
uint8_t info[64];                              // 8 little-endian U64s
uint64_t r = clever_jpeg_info(src, n, info, 64);   // width, height, components (1 or 3),
                                               // progressive, max h, max v, workspace
                                               // size, components are YCbCr
uint64_t ws_n = clever_jpeg_decode_ws_size(src, n);
uint8_t *ws = malloc(ws_n), *px = malloc(width * height * 3);
r = clever_jpeg_decode(px, width * height * 3, src, n, 0 /* RGB */, ws, ws_n);
if (clever_jpeg_is_error(r)) { code = clever_jpeg_error_code(r); }

// encoding
uint64_t ews = clever_jpeg_encode_ws_size(w, h, 0 /* RGB */, 2 /* 4:2:0 */);
uint64_t cap = clever_jpeg_encode_bound(w, h, 0, 2);
r = clever_jpeg_encode(out, cap, px, w * h * 3, w, h, 0, 85 /* quality */, 2, 0 /* restart */, ews_buf, ews);
```

- Decoding formats: 0 RGB (3 bytes a pixel), 1 RGBA (alpha 255), 2 GRAY (the luminance; the
  chroma of a color image is then not transformed at all).
- Encoding: pixels in the same formats (alpha ignored); quality 1..100; subsampling 0
  (4:4:4), 1 (4:2:2), 2 (4:2:0); a restart interval in MCUs or 0. Baseline, Annex K Huffman
  tables, JFIF header.
- A result is a size or an error: `clever_jpeg_is_error(r)`, `clever_jpeg_error_code(r)`.
- Decoded: 1 or 3 components (gray, YCbCr, RGB by Adobe marker or component ids), 8-bit
  samples, any sampling factors with integral ratios (4:4:4, 4:2:2, 4:2:0, 4:4:0, 4:1:1,
  4:1:0, ..), restart intervals, interleaved and non-interleaved scans, progressive with
  spectral selection and successive approximation, sequential scans without DHT (the
  Annex K tables, as Motion-JPEG frames need). Not decoded (error 21): arithmetic coding, lossless and
  hierarchical frames, 12-bit samples, CMYK/YCCK.
- The decoder's workspace is 38,656 bytes of tables plus one MCU row of samples; a
  progressive or multi-scan file also needs 2 bytes per coefficient.

### Error codes

| Code | Meaning |
|---|---|
| 1 | the output does not fit the destination |
| 2 | the workspace is smaller than its size function says |
| 3 | an argument out of range |
| 10 | the data does not start with SOI |
| 11 | the data ends inside a segment or before EOI |
| 12 | a segment length below 2, or wrong for its marker |
| 13 | bytes that are not a marker where one must be, or a marker out of place |
| 14 | a quantization table with a bad precision or id, or a zero entry |
| 15 | a Huffman table with a bad class or id, too many symbols, or an invalid code |
| 16 | a frame header with invalid fields, or a second frame header |
| 17 | a scan header with invalid fields or before the frame header |
| 18 | a restart interval segment of the wrong length |
| 19 | a scan names a table that was not defined |
| 20 | scans out of order, repeated or missing |
| 21 | not supported: arithmetic coding, lossless, hierarchical, 12-bit, CMYK, DNL |
| 22 | sampling factors outside 1..4, not integral ratios, or an MCU above 10 blocks |
| 23 | a dimension above 65500 |
| 30 | bits that are no codeword of the table |
| 31 | a zero run or EOB run past the end of its block, band or scan |
| 32 | the entropy-coded data ends before the scan does |
| 33 | bytes after the end of a scan's data and before the next marker |
| 34 | a restart marker missing, misplaced or out of sequence |
| 35 | a refinement scan codes a new coefficient that is not ±1 |

## Building

`dist/` holds generated files; any C compiler builds `dist/clever_jpeg.c`
(`clang -O3 -c dist/clever_jpeg.c`). To regenerate them from `src/`: `tools/dist.sh`, which
needs the `clever` compiler (`$CLEVER_BIN`, or `clever` on `PATH`, or a cleverlang checkout
next to this repository).

## Tests

`tests/run.sh` is the gate (`--full` for the long tier). Expected outputs never come from
the code under test; they are libjpeg-turbo's.

1. **Obligations**: `clever prove` of every module (50 laws, each proven by the Clever
   kernel, no `sorry`); the 8 exports `@noabort(strict)`; `--require-noabort` builds of C
   and of both wasm routes; no trap site on the C or the wasm target (`tools/sites.py`); no
   `unsafe`.
2. **Decoding**: a generated corpus (`tests/corpus.py`: 18 sampling layouts, qualities
   1..100, five progressive scan scripts, restart intervals, gray, RGB, non-interleaved and
   mixed scans, sizes around the block and MCU boundaries) and the benchmark images, byte
   for byte libjpeg-turbo's in RGB, RGBA and GRAY, also under ASan/UBSan; exact buffer
   sizes; independence from the workspace's contents.
3. **Encoding**: `tests/c/enccheck.c`, byte for byte libjpeg-turbo's files.
4. **Differential fuzzing** under ASan/UBSan (`tests/c/dfuzz.c`): mutated streams against
   libjpeg-turbo, random images through both encoders, verdicts against zune-jpeg and
   jpeg-decoder.
5. **Wasm**: both routes decode the corpus to libjpeg-turbo's pixels and encode to its bytes.
6. `dist/` regenerates byte for byte.

Beyond the gate, the 40,000 JPEG files found on the development machine (photographs, web
images, textures; 4:4:4, 4:2:2, 4:2:0, gray, progressive) were decoded in all three
formats: 39,999 give libjpeg-turbo's bytes and one is rejected by both decoders.

## Proofs

docs/DESIGN.md lists the laws and says what they do and do not cover. In short: the zig-zag
order is Figure A.6 and a bijection; Huffman table entries are sound (a fused entry holds
the value the bits spell; canonical codes are prefix-free and fit the table); `EXTEND` and
the refill arithmetic; the IDCT's and FDCT's unsigned-product formulation equals the signed
one, and the output stage equals a clamp; the color constants give libjpeg's table values
for every input; segment framing advances and stays inside the data; the workspace layout
cannot overflow. That the vector code computes its lane-wise meaning, and that the whole is
a JPEG codec, is tested, not proven.

## Benchmarks

`bench/run.sh` (see BENCHMARKS.md for the method and the results). It needs libjpeg-turbo
built from source with `-O3 -mcpu=native` at `out/third_party/ljt-build/libjpeg.a`:

```sh
mkdir -p out/third_party && cd out/third_party
curl -sL https://codeload.github.com/libjpeg-turbo/libjpeg-turbo/tar.gz/refs/tags/3.2.1 | tar xz
mv libjpeg-turbo-3.2.1 ljt-src && mkdir ljt-build && cd ljt-build
cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_FLAGS_RELEASE="-O3 -mcpu=native" \
      -DENABLE_SHARED=0 -DWITH_TURBOJPEG=0 ../ljt-src && ninja jpeg-static
```

## Responsible disclosure

The fuzzers run third-party decoders on malformed input. An input that crashes or corrupts
one of them (libjpeg-turbo, zune-jpeg, jpeg-decoder, stb_image) is never written to this
repository or its test output: `tests/c/dfuzz.c` puts it in `~/.clever-security-inbox`
(mode 700), to be reported to that project's maintainers privately.

## Layout

`src/` the Clever sources (docs/DESIGN.md has the module table); `dist/` the generated
drop-in files; `tests/` the gate, the corpus generator and the C and Node harnesses;
`bench/` the benchmark corpus generator, harnesses and the Rust comparison library;
`tools/` the compiler wrapper, the proof runner, the trap-site lister and the host lock.
