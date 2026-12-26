# clever-brotli

Decode Brotli streams and encode `br` payloads at qualities **0–4**. The decoder
handles compressed, stored and metadata blocks, context maps and static dictionary
references. The encoder uses LZ77 and can store an incompressible block verbatim.

The memory-safe implementation in [`src/`](src/) targets **CleverLang 0.5**:
**0 C files, 0 `unsafe` blocks**. Generated C (built locally in `out/dist/`) and external test
harnesses are separate from the library source.

## Try it

Encode a short string, then decode **only the bytes written** and compare them with the input.
Create a `demo/` directory in this checkout with these two files.

`demo/clever.toml`

```toml
[package]
name = "demo"

[deps]
brotli = { path = ".." }
```

`demo/main.clvr`

```clever
package demo

import brotli.*

fun main(io: Io): U8 {
  val text = "hello".utf8
  var dst = Bytes.zeros(clever_brotli_encode_bound(text.len))
  var ws = Bytes.zeros(clever_brotli_encode_ws_size(3u32))
  val n = clever_brotli_encode(dst, text, 3u32, 16u32, ws)
  if (clever_brotli_is_error(n)) { return 1u8 }
  var out = Bytes.zeros(text.len)
  var scratch = Bytes.zeros(clever_brotli_decode_ws_size())
  val size = clever_brotli_decode(out, dst.sub(0u64, n), scratch)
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

- `clever_brotli_encode_bound(n)` sizes the destination. Use the same quality for
  `clever_brotli_encode_ws_size` and `clever_brotli_encode`. The window parameter
  is a bit count from 10 to 24; the largest backward distance is `2^w - 16`.
- Brotli does not declare the decoded size. Supply a destination capped by your
  application, plus `clever_brotli_decode_ws_size()` bytes of reusable workspace.
  The decoder rejects invalid window codes, nonzero padding, truncated streams
  and bytes after the final block.
- Both codec calls return a `U64` length or an encoded error. Check
  `clever_brotli_is_error` before slicing. `clever_brotli_error_code` distinguishes
  a short destination (`1`) from a short workspace (`2`); see [all codes](src/errors.clvr).

## Proofs

**24 laws proven (24 by bit-vector reasoning), 0 failed, 0 vacuous.**
All 8 [exports](src/api.clvr) satisfy `@noabort(strict)`. The caller supplies
the buffers and workspace.

The laws cover reader refill and alignment, Huffman entry packing and lookup
bounds, backward distances, window and meta-block header round trips, encoded
size bounds and error tagging. [Field laws](src/laws.clvr) model the bit operations
of the mutable codec; they do not prove whole-stream round trips.

From the repository root, with the `feat/05-monorepo-ir` pre-release compiler
on `PATH`, run the same checks in Bash. Export obligations are separate from
the law count.

```bash
set -e
proofs=$(mktemp -d)
clever check src/api.clvr
clever prove src/api.clvr -o "$proofs/api.clvr.json"
for f in src/encode.clvr src/errors.clvr src/laws.clvr; do
  clever check "$f"
  clever prove "$f" -o "$proofs/${f//\//-}.json"
  clever laws "$f" --vacuity
done
```

## License

[Apache License 2.0 with LLVM Exceptions](LICENSE) (`Apache-2.0 WITH LLVM-exception`).
