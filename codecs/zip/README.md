# clever-zip

Read and write ZIP and ZIP64 archives one entry at a time. Store bytes directly
or use DEFLATE. The same package writes gzip members and decodes concatenated
members, checking each trailer’s CRC-32 and size.

The memory-safe implementation in [`src/`](src/) targets **CleverLang 0.5**:
**0 C files, 0 `unsafe` blocks**. Generated C (built locally in `out/dist/`) and external test
harnesses are separate from the library source.

## Try it

Check an ordinary name and reject a parent-directory traversal before extracting anything.
Create a `demo/` directory in this checkout with these two files.

`demo/clever.toml`

```toml
[package]
name = "demo"

[deps]
zip = { path = ".." }
```

`demo/main.clvr`

```clever
package demo

import zip.*

fun main(io: Io): U8 {
  if (clever_zip_path_check("notes.txt".utf8) != 0u64) { return 1u8 }
  if (clever_zip_path_check("../notes.txt".utf8) == 0u64) { return 2u8 }
  0u8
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

## Reading an archive safely

1. Allocate state with `clever_zip_state_size()` and an entry buffer with
   `clever_zip_info_size()`. `clever_zip_open(src, st)` returns an entry count
   or an encoded error. Check it with `clever_zip_is_error` before iterating.
2. Start at `clever_zip_first(st)`. Each `clever_zip_next(src, st, pos, 0u32, info)`
   fills `info` and returns the next position or an error. The little-endian `U64`
   fields include the name offset and length at bytes 8 and 16, uncompressed size
   at 56 and entry kind at 96. See the [entry layout](src/zipread.clvr).
3. Enforce per-entry and total output limits. `clever_zip_extract(dst, src, info, ws)`
   uses `clever_zip_inflate_ws_size()` bytes of workspace and checks the decoded
   size and CRC-32. Discard output on error. `clever_zip_error_code` returns the code.

**Zip Slip:** keep flags at `0`. The [name check](src/fields.clvr) rejects empty
names, absolute paths, drive prefixes, NUL, backslashes and `..` components.
`clever_zip_path_check` returns `0` for a permitted name or the plain code `48`.
Flag `1` bypasses the path check. Extraction writes bytes, not files: the caller
must still prevent symlink traversal and handle duplicate names safely.

To write an archive, keep each entry’s name and `info` from `clever_zip_write_entry`,
emit its central header with `clever_zip_write_central`, then finish the directory
with `clever_zip_write_end`. See [the writer](src/zipwrite.clvr) for offset tracking.

## Proofs

**18 laws proven (15 by bit-vector reasoning), 0 failed, 0 vacuous.** **10 additional properties were tested, not proved.**
All 27 [exports](src/api.clvr) satisfy `@noabort(strict)`. The caller supplies
the buffers and workspace.

The laws cover ZIP64 sentinels, field and DOS time packing, gzip flags,
Huffman lookups and error tagging. Path and UTF-8 validation, archive round trips
and other [property checks](tests/tested_laws.txt) are tested separately, not
counted as proofs. These are not filesystem confinement proofs.

From the repository root, with the `feat/05-monorepo-ir` pre-release compiler
on `PATH`, run the same checks in Bash. Export obligations are separate from
the law count.

```bash
set -e
proofs=$(mktemp -d)
clever check src/api.clvr
clever prove src/api.clvr -o "$proofs/api.clvr.json"
for f in src/checksum.clvr src/errors.clvr src/fields.clvr src/gzip.clvr \
         src/huffdec.clvr src/laws.clvr tests/unit/laws.clvr; do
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
