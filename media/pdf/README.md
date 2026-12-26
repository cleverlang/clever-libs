# clever-pdf

Read and rewrite PDF structure without rendering pages. Inspect metadata, fonts
and attachments, count pages, or assemble a new document by selecting, rotating
and reordering pages. The reader handles cross-reference tables, cross-reference
streams and object streams, with a recovery scan for damaged indexes.

The memory-safe implementation in [`src/`](src/) targets **CleverLang 0.5**:
**0 C files, 0 `unsafe` blocks**. Generated C (built locally in `out/dist/`) and external test
harnesses are separate from the library source.

## Try it

Count pages in a small document with no cross-reference table. This exercises the recovery path.
Create a `demo/` directory in this checkout with these two files.

`demo/clever.toml`

```toml
[package]
name = "demo"

[deps]
pdf = { path = ".." }
```

`demo/main.clvr`

```clever
package demo

import pdf.*

fun main(io: Io): U8 {
  val src = "%PDF-1.4\n1 0 obj << /Type /Catalog /Pages 2 0 R >> endobj\n2 0 obj << /Type /Pages /Kids [3 0 R] /Count 1 >> endobj\n3 0 obj << /Type /Page /Parent 2 0 R /MediaBox [0 0 72 72] >> endobj\n%%EOF\n".utf8
  val pages = pdf_page_count(src, Bytes())
  if (pdf_is_error(pages)) { return 1u8 }
  if (pages == 1u64) { 0u8 } else { 2u8 }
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

## Document operations and limits

- `pdf_page_count(src, password)` returns a `U64`. Check `pdf_is_error` before
  using it; `pdf_error_code` returns the [error code](src/pdferr.clvr). An empty
  password is `Bytes()`. `pdf_info`, `pdf_fonts` and `pdf_attachments` return JSON
  bytes. Byte-returning operations report errors as `!<code> <reason>`.
- `pdf_rewrite(src, password, flags)` writes a fresh document. For `pdf_assemble`,
  concatenate the inputs, pass their little-endian `U32` lengths and describe
  output pages as little-endian `U32` triples: document (from 1), page (from 0),
  extra rotation (a multiple of 90 degrees). See [assembly](src/ops.clvr).
- The [reader](src/load.clvr) bounds page-tree depth at 256 and the object table
  at 2,097,152 entries. Parsing and serialization allocate within a declared
  3584 MiB heap limit. Resource exhaustion is still possible. Apply application
  limits before loading untrusted files. Recovery is not sanitization.

## Proofs

**24 laws proven (21 by bit-vector reasoning), 0 failed, 0 vacuous.** **1 additional property was tested, not proved.**
All 11 [exports](src/api.clvr) satisfy `@noabort`; 2 satisfy `@noabort(strict)`.
The 9 allocating calls exclude resource, boundary and host traps from that guarantee.

The laws cover rotations, hex decoding, error tagging, predictors and embedded
DEFLATE and checksum arithmetic. The CRC segment shift property is tested
separately. These are local invariants, not a proof of document validity or
cryptographic security.

From the repository root, with the `feat/05-monorepo-ir` pre-release compiler
on `PATH`, run the same checks in Bash. Export obligations are separate from
the law count.

```bash
set -e
proofs=$(mktemp -d)
clever check src/api.clvr
clever prove src/api.clvr -o "$proofs/api.clvr.json"
for f in src/checksum.clvr src/errors.clvr src/huffdec.clvr src/laws.clvr; do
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
