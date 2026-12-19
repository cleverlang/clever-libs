# clever-zstd

Compress a buffer into a Zstandard frame or decode concatenated frames, including
skippable frames. The encoder supports levels **1–19**; level `0` selects `3`.
This is a one-shot codec: no streaming state or external dictionaries.

The memory-safe implementation in [`src/`](src/) targets **CleverLang 0.5**:
**0 C files, 0 `unsafe` blocks**. Generated C in `dist/` and external test
harnesses are separate from the library source.

## Try it

Compress a string at level 3 and decode the resulting frame back into a fixed-size buffer.
Create a `demo/` directory in this checkout with these two files.

`demo/clever.toml`

```toml
[package]
name = "demo"

[deps]
zstd = { path = ".." }
```

`demo/main.clvr`

```clever
package demo

import zstd.*

fun main(io: Io): U8 {
  val text = "hello".utf8
  var dst = Bytes.zeros(clever_zstd_compress_bound(text.len))
  val n = clever_zstd_compress(dst, text, 3i32)
  if (clever_zstd_is_error(n)) { return 1u8 }
  var out = Bytes.zeros(text.len)
  val size = clever_zstd_decompress(out, dst.sub(0u64, n))
  if (size == text.len && out == text) { 0u8 } else { 2u8 }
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

## Buffer contract

The convenience calls allocate scratch space. For repeated operations use
`clever_zstd_compress_ws` with `clever_zstd_cctx_size(level, n)` bytes or
`clever_zstd_decompress_ws` with `clever_zstd_dctx_size()` bytes. The former
also accepts a checksum flag. Both workspace calls are `@noabort(strict)`.

Check codec results with `clever_zstd_is_error` and obtain the code with
`clever_zstd_error_code`. The separate `clever_zstd_get_frame_content_size`
query describes **only the first frame**. It returns `CONTENTSIZE_UNKNOWN` for
an absent size and `CONTENTSIZE_ERROR` for a bad header. Never allocate directly
from an untrusted size: cap the destination and check the decode result. The
[frame reader](src/frame.clvr) checks block sizes, declared content sizes and
checksums when present. Nonzero dictionary IDs are rejected.

## Proofs

**29 laws proven (24 by bit-vector reasoning), 0 failed, 0 vacuous.** **2 additional properties were tested, not proved.**
All 10 [exports](src/zstd.clvr) satisfy `@noabort`; 8 satisfy `@noabort(strict)`.
The 2 allocating calls exclude resource, boundary and host traps from that guarantee.

The laws cover backward bit reads, writer flushes, FSE state ranges, [frame and
block fields](src/laws.clvr), workspace bounds, checksum finalization and error
encoding. The two length-code coverage properties are tested separately, not
included in the proof count.

From the repository root, with the `feat/05-monorepo-ir` pre-release compiler
on `PATH`, run the same checks in Bash. Export obligations are separate from
the law count.

```bash
set -e
proofs=$(mktemp -d)
clever check src/zstd.clvr
clever prove src/zstd.clvr -o "$proofs/zstd.clvr.json"
for f in src/bitstream.clvr src/bitwriter.clvr src/block_enc.clvr src/errors.clvr \
         src/fse.clvr src/laws.clvr src/xxhash64.clvr; do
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
