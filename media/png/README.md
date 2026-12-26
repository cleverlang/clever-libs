# clever-png

Decode PNGs to packed rows or RGBA8, including Adam7 interlacing, palettes and
transparency. Encode non-interlaced images from their stored pixel layout. The
package also exposes raw DEFLATE, zlib, CRC-32 and Adler-32 operations.

The memory-safe implementation in [`src/`](src/) targets **CleverLang 0.5**:
**0 C files, 0 `unsafe` blocks**. Generated C (built locally in `out/dist/`) and external test
harnesses are separate from the library source.

## Try it

Encode a black RGB pixel, then read the dimensions back from the PNG header.
Create a `demo/` directory in this checkout with these two files.

`demo/clever.toml`

```toml
[package]
name = "demo"

[deps]
png = { path = ".." }
```

`demo/main.clvr`

```clever
package demo

import png.*

fun main(io: Io): U8 {
  val pixels = Bytes.zeros(3u64)
  var dst = Bytes.zeros(clever_png_encode_bound(1u32, 1u32, 2u32, 8u32, 0u32))
  var ws = Bytes.zeros(clever_png_encode_ws_size(1u32, 1u32, 2u32, 8u32))
  val n = clever_png_encode(dst, pixels, 1u32, 1u32, 2u32, 8u32, Bytes(), 6u32, ws)
  if (clever_png_is_error(n)) { return 1u8 }
  var info = Bytes.zeros(64u64)
  val status = clever_png_info(dst.sub(0u64, n), info)
  if (clever_png_is_error(status)) { return 2u8 }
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

`clever_png_info(src, info)` writes 64 bytes: width, height, depth, color type,
interlace, raw size, RGBA8 size and workspace size as little-endian `U64` fields.
The metadata and workspace queries **skip CRC checks**. Cap pixel and workspace
sizes before allocating; a readable header alone does not validate the image.

Choose `0u32` for raw rows or `1u32` for RGBA8. Pass that format to both
`clever_png_decode_ws_size(src, fmt)` and `clever_png_decode(dst, src, fmt, ws)`.
Full decoding checks chunk order, critical and ancillary CRCs, palette indices
and the end of the image. Check `clever_png_is_error` before using any size;
`clever_png_error_code` identifies the [failure](src/errors.clvr). Only the
reported output prefix holds decoded pixels.

## Proofs

**21 laws proven (16 by bit-vector reasoning), 0 failed, 0 vacuous.** **1 additional property was tested, not proved.**
All 17 [exports](src/api.clvr) satisfy `@noabort(strict)`. The caller supplies
the buffers and workspace.

The laws cover capped image arithmetic, Adam7 coverage, Paeth and Average
filters, Huffman table packing, checksums and error encoding. The CRC segment
shift property is tested separately, not counted as a proof. These are local
invariants, not a proof of whole-image fidelity.

From the repository root, with the `feat/05-monorepo-ir` pre-release compiler
on `PATH`, run the same checks in Bash. Export obligations are separate from
the law count.

```bash
set -e
proofs=$(mktemp -d)
clever check src/api.clvr
clever prove src/api.clvr -o "$proofs/api.clvr.json"
for f in src/checksum.clvr src/chunks.clvr src/errors.clvr src/filter.clvr \
         src/huffdec.clvr; do
  clever check "$f"
  clever prove "$f" -o "$proofs/${f//\//-}.json"
  clever laws "$f" --vacuity
done
# Exercise the properties the prover reports as unproven.
while read -r file law rest; do
  case "$file" in src/*|tests/*) clever test "$file" --law "$law" --n 16 ;; esac
done < tests/tested_laws.txt
```

## License

[Apache License 2.0 with LLVM Exceptions](LICENSE) (`Apache-2.0 WITH LLVM-exception`).
