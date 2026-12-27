# clever-jpeg

Decode baseline, extended-sequential and progressive Huffman JPEGs. Encode
baseline JPEGs from RGB, RGBA or grayscale pixels. The decoder accepts 8-bit
samples with one or three components, not arithmetic-coded, lossless or CMYK images.

The memory-safe implementation in [`src/`](src/) targets **CleverLang 0.5**:
**0 C files, 0 `unsafe` blocks**. Generated C (built locally in `out/dist/`) and external test
harnesses are separate from the library source.

## Try it

Encode a black RGB pixel at quality 85 with 4:4:4 sampling, then read its dimensions.
Create a `demo/` directory in this checkout with these two files.

`demo/clever.toml`

```toml
[package]
name = "demo"

[deps]
jpeg = { path = ".." }
```

`demo/main.clvr`

```clever
package demo

import jpeg.*

fun main(io: Io): U8 {
  val pixels = Bytes.zeros(3u64)
  var dst = Bytes.zeros(clever_jpeg_encode_bound(1u32, 1u32, 0u32, 0u32))
  var ws = Bytes.zeros(clever_jpeg_encode_ws_size(1u32, 1u32, 0u32, 0u32))
  val n = clever_jpeg_encode(dst, pixels, 1u32, 1u32, 0u32, 85u32, 0u32, 0u32, ws)
  if (clever_jpeg_is_error(n)) { return 1u8 }
  var info = Bytes.zeros(64u64)
  val status = clever_jpeg_info(dst.sub(0u64, n), info)
  if (clever_jpeg_is_error(status)) { return 2u8 }
  if (info.loadLe64(0u64) == 1u64 && info.loadLe64(8u64) == 1u64) { 0u8 } else { 3u8 }
}
```

Build and run on Apple silicon from the repository root. Success exits silently
with status `0`.

```sh
cd demo
clever check main.clvr
clever c main.clvr --exe --platform darwin-arm64 --llvm --cleverlibc -o demo
./demo
```

## Decoding untrusted input

`clever_jpeg_info(src, info)` writes 64 bytes of little-endian `U64` fields:
width, height, component count, progressive flag, maximum horizontal and vertical
sampling factors, workspace size and the YCbCr flag. This header query does not
validate the whole scan. Limit pixel count and workspace bytes before allocating.

Use `clever_jpeg_decode_ws_size(src)` for scratch space, then call
`clever_jpeg_decode(dst, src, fmt, ws)` with `0u32` for RGB, `1u32` for RGBA or
`2u32` for grayscale. The decoder checks both buffer sizes and rejects invalid
segment lengths and out-of-order scans. Check `clever_jpeg_is_error` before using
any returned size; `clever_jpeg_error_code` identifies the [failure](src/errors.clvr).

The encoder accepts quality 1–100, ignores input alpha and supports 4:4:4, 4:2:2
and 4:2:0 sampling. Set the restart interval to zero to disable restart markers.

## Proofs

**68 laws proven, 0 failed, 0 vacuous.**
All 8 [exports](src/api.clvr) satisfy `@noabort(strict)`. The caller supplies
the buffers and workspace.

The laws cover segment bounds and progress, Huffman entry packing and prefix
separation, zig-zag tables, DCT bias arithmetic, color conversion and workspace
sizes. These are local invariants, not a proof of end-to-end pixel equivalence.

From the repository root, with the `feat/05-monorepo-ir` pre-release compiler
on `PATH`, run the same checks in Bash. Export obligations are separate from
the law count.

```bash
set -e
proofs=$(mktemp -d)
clever check src/api.clvr
clever prove src/api.clvr -o "$proofs/api.clvr.json"
for f in src/bits.clvr src/color.clvr src/decode.clvr src/encode.clvr \
         src/errors.clvr src/fdct.clvr src/huffdec.clvr src/huffenc.clvr \
         src/idct.clvr src/markers.clvr src/prog.clvr src/tables.clvr src/upsample.clvr; do
  clever check "$f"
  clever prove "$f" -o "$proofs/${f//\//-}.json"
  clever laws "$f" --vacuity
done
```

## License

[Apache License 2.0 with LLVM Exceptions](LICENSE) (`Apache-2.0 WITH LLVM-exception`).
