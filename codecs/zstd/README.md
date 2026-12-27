# clever-zstd

Compress a buffer into a Zstandard frame or decode concatenated frames, including
skippable frames. The encoder supports levels **1–19**; level `0` selects `3`.
Both directions support caller-owned streaming state, raw content dictionaries
and formatted Zstandard dictionaries (RFC 8878 §5).

The memory-safe implementation in [`src/`](src/) targets **CleverLang 0.5**:
**0 C implementation files, 0 `unsafe` blocks**. Generated C (built locally in `out/dist/`) and external test
harnesses are separate from the library source.

## Try it

Compress a string at level 3 and decode the resulting frame back into a fixed-size buffer.
Create `codecs/zstd/demo/` in this checkout with these two files.

`codecs/zstd/demo/clever.toml`

```toml
[package]
name = "demo"

[deps]
zstd = { path = ".." }
```

`codecs/zstd/demo/main.clvr`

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
cd codecs/zstd/demo
clever check main.clvr
clever c main.clvr --exe --platform darwin-arm64 --llvm --cleverlibc -o demo
./demo
```

## Use from other languages

Include [`include/clever_zstd.h`](include/clever_zstd.h) and link the library that
`python3 tools/ffi/ship.py codecs/zstd` (from the repository root) builds straight from LLVM IR.
Python, Rust, JavaScript, Java and Go wrappers are in [`bindings/`](bindings/).

## Buffer contract

The convenience calls allocate scratch space. For repeated operations use
`clever_zstd_compress_ws` with `clever_zstd_cctx_size(level, n)` bytes or
`clever_zstd_decompress_ws` with `clever_zstd_dctx_size()` bytes. The former
also accepts a checksum flag. Both workspace calls are `@noabort(strict)`.
One-shot compression rejects inputs of `0xFFFFFFF0` bytes or more with error 42.
Both decoders reject window descriptors with a window log above 31 (error 16),
regardless of available memory.

Check codec results with `clever_zstd_is_error` and obtain the code with
`clever_zstd_error_code`. The separate `clever_zstd_get_frame_content_size`
query describes **only the first frame**. It returns `CONTENTSIZE_UNKNOWN` for
an absent size and `CONTENTSIZE_ERROR` for a bad header. Never allocate directly
from an untrusted size: cap the destination and check the decode result. The
[frame reader](src/frame.clvr) checks block sizes, declared content sizes and
checksums when present. Calls without a dictionary reject nonzero dictionary IDs.

## Dictionaries

The signatures below use Clever arguments. In the
[generated C header](include/clever_zstd.h) each byte buffer expands to a pointer
and a `uint64_t` length in bytes. Mutable arguments must be disjoint from all
other arguments. Use the same workspace sizes and compression bound as for
the one-shot calls.

- `clever_zstd_compress_using_dict(dst, src, dict, level, checksum, ws)` writes
  one frame with a content size. It includes the dictionary ID when nonzero.
- `clever_zstd_decompress_using_dict(dst, src, dict, ws)` accepts concatenated
  frames. Each frame starts with the original dictionary state.
- For repeated decoding allocate `clever_zstd_ddict_size()` bytes, call
  `clever_zstd_ddict_init(ddict, dict)` once, then pass the unchanged buffer to
  `clever_zstd_decompress_using_ddict(dst, src, ddict, ws)`. The prepared
  dictionary owns its content and initial decoding tables. The default fits
  1 MiB of content. Each extra byte allocated adds one byte of capacity.
- `clever_zstd_get_dict_id_from_dict(dict)` and
  `clever_zstd_get_dict_id_from_frame(src)` inspect the dictionary header or
  first frame. Zero means no readable ID. These queries do not validate tables.

An empty dictionary selects ordinary decoding or compression. A dictionary
starting with little-endian magic `0xEC30A437` supplies a nonzero ID, Huffman tree,
offset, match-length and literal-length FSE tables, three repeat offsets
and content. Raw dictionaries must contain at least eight bytes. A shorter
nonempty dictionary or a malformed formatted dictionary gives error 30.
The decoder checks nonzero frame IDs (error 32 on mismatch).
Raw history and frames with no ID require the application to select the
correct dictionary. Enable checksums to detect accidental mismatches.

## Streaming

Initialize a caller-owned buffer and keep its contents and length across
calls. Initialization returns zero on success. The stream copies any dictionary
it needs. In C, `consumed` and `produced` are separate `uint64_t *` outputs
giving the counts for **this call**. Check every result with
`clever_zstd_is_error` before interpreting it as a hint. Reinitialize after
an error.

### Decode

Allocate `clever_zstd_dstream_size()` bytes and call
`clever_zstd_dstream_init(state, dict)` (use `NULL, 0` for no dictionary in C).
Call `clever_zstd_decompress_stream(state, dst, src, consumed, produced)`
with any chunk sizes. Advance by the consumed count and deliver exactly the
produced bytes. The function may need to drain output even with empty input.
Give it output capacity whenever pending bytes prevent progress.

A positive result hints at input needed or output pending. Zero marks the end
of **one** frame, including a skippable frame. Pass remaining input back with
the same state to decode the next frame. A positive hint at EOF after draining
output indicates truncation. Output can precede checksum verification, so
wait for frame completion before committing data that requires verification.

The decoder stages one block, slides its history within a frame and resets it
at frame boundaries. It accepts absent content sizes and verifies any declared
size and XXH64 checksum. The default window capacity is 8 MiB. For larger
windows add the difference to the state size. A window beyond capacity gives
error 16. Streaming dictionary content has a fixed 1 MiB limit (error 66).
Extra stream state increases only the window capacity. A prepared dictionary
for one-shot decoding can grow beyond 1 MiB as described above.

### Encode

Allocate `clever_zstd_cstream_size(level)` bytes. Initialize with
`clever_zstd_cstream_init(state, level, checksum)` or
`clever_zstd_cstream_init_using_dict(state, level, checksum, dict)`.

1. Feed `clever_zstd_compress_stream(state, dst, src, consumed, produced)`
   until the input is consumed. A positive hint describes pending bytes or
   space left in the input block. Always collect the reported output.
2. To make a partial block available immediately, repeat
   `clever_zstd_flush_stream(state, dst, produced)` until zero. Continue
   feeding the same frame afterward.
3. Repeat `clever_zstd_end_stream(state, dst, produced)` until zero to write
   the last block and optional checksum. Reinitialize for a new frame.

Streaming frames omit the content size (`CONTENTSIZE_UNKNOWN`). Both stream
compression and dictionary compression use a greedy parser with a 512 KiB
history limit and a level-dependent hash table. Matches can cross from
dictionary content into the input. The encoder honors the initial repeat
offsets and emits its own entropy descriptions. Frequent flushes increase
overhead, so size output incrementally when flushing.

## Proofs

**39 laws proven (34 by bit-vector reasoning), 0 failed, 0 vacuous.** **2 additional properties were tested, not proved.**
All 26 [exports](src/zstd.clvr) satisfy `@noabort`. The 24 caller-owned exports satisfy `@noabort(strict)`.
The 2 allocating calls exclude resource, boundary and host traps from that guarantee.

The laws cover backward bit reads, writer flushes, FSE state ranges, [frame and
block fields](src/laws.clvr), workspace bounds, checksum finalization,
dictionary IDs and repeat-offset bounds, chunk progress, history compaction
and error encoding. The two length-code coverage properties are tested separately, not
included in the proof count.

Run `bash tests/run.sh` from this package with Clever 0.5, Python 3, Clang,
Node, `wasm-ld`, the zstd CLI and libzstd development files. This includes differential
tests against libzstd 1.5.7, sanitizers, and LLVM and direct Wasm builds.
The Wasm build needs a compiler that admits the existing Boolean checksum
parameter under strict no-abort checking.

For the proof checks alone, run these commands in Bash. Export obligations are separate from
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
