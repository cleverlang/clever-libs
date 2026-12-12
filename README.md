# clever-pdf

PDF structure reading and writing in pure CleverLang, for the PDF tools of clevertools
(join, split, keep/remove/reorder/rotate/duplicate pages, metadata read/strip, page count
and sizes, fonts and attachments lists, compress/rewrite, unlock/lock) in place of pdf-lib
1.17.1 and @cantoo/pdf-lib. Rendering is out of scope (that stays pdf.js).

- every export `@noabort` (no trap except the allocator running out of memory), 0 `unsafe`.
  `pdf_is_error` and `pdf_error_code` are `@noabort(strict)`. The other nine are plain
  `@noabort` because they return `Bytes` and so allocate, and `@noabort(strict)` forbids
  allocation. Allocation is the only thing strict rejects for them: the gate builds a copy
  with every export strict and requires each failure to read `allocates: yes, check
  points: 0, host calls: 0` (no recursion, no host call). The heap is capped by
  `@limits(heap = 3584 MiB)`. A PDF parser that does not allocate would need the caller to
  size a workspace for every decoded object stream and for the output in advance, which
  clevertools cannot know before parsing, so the Bytes API was chosen (the same shape as
  the clevertools wasm cores, `&Bytes` in, `Bytes` out).
- strict translation validation of the C; C, LLVM wasm and the verified `--direct` wasm all
  built with `--require-noabort`
- differential tests against pdf.js and pdf-lib on a generated corpus and on PDFs found on
  the host; ASan/UBSan mutation fuzzing of every export
- 5.8-39x faster than pdf-lib in Node on every benchmarked operation (BENCHMARKS.md)

## What it reads

- a strict tokenizer and object parser: every object type, indirect references, strings
  (literal with escapes, hex), names with `#xx`, comments, streams with a direct or
  indirect `/Length` (checked against `endstream`, which wins when the length is wrong)
- classic xref tables and trailers, xref streams (any `/W`, `/Index`, PNG predictors) and
  object streams (PDF 1.5+), incremental updates (the `/Prev` chain, newest entry wins,
  hybrid files' `/XRefStm`), offsets relative to a header preceded by junk
- a recovery scan when the xref is missing or broken (every `N G obj`, the last trailer or
  a synthesized one, the catalog found by `/Type /Catalog`), like pdf-lib's lenient load;
  `info.recovered` says when it ran
- a trailer `/Root` that is not a usable catalog (missing, dangling, not a reference, or
  naming the `/Pages` node or a page): the `/Type /Catalog` object with the highest number
  whose `/Pages` is a dictionary, as pdf-lib's `maybeRecoverRoot`; with no catalog at all
  but `/Root` naming a page tree node or a page, a catalog synthesized over it; otherwise
  error 32. pdf.js 4 rejects most of these files (tests/js/corpus.mjs, `root-*`)
- filters: FlateDecode (zlib or raw, lenient about truncated data), PNG predictors 10-15
  and TIFF predictor 2, ASCIIHexDecode, ASCII85Decode, RunLengthDecode, LZWDecode, and
  chains of them; image codecs (DCT, JPX, JBIG2, CCITT) are passed through untouched
- the page tree flattened with inherited `/Resources`, `/MediaBox`, `/CropBox`, `/Rotate`;
  cycles and depth > 256 rejected, non-page kids skipped
- the standard security handler: RC4 40-bit (R2), RC4 128-bit (R3), AES-128 (V4 R4,
  crypt filters incl. Identity), AES-256 (V5 R5/R6), with the user or the owner password
  (owner password recovers the user key for R2-R4; R6 hashing per ISO 32000-2)

## What it writes

A fresh, compact file: only objects reachable from the catalog (and Info), renumbered
densely; optional object streams (100 objects each) and a cross-reference stream; optional
Flate compression of unfiltered streams; decrypted, or encrypted with AES-256 (V5 R6, a
fresh IV per string and stream derived from the caller's seed). Pages that are selected,
reordered, duplicated or rotated are rewritten as standalone page objects with their
inherited attributes made explicit, under one new flat page tree.

## API

Every export takes the PDF bytes and a password (empty for none; a file whose user password
is empty opens without one). A `Bytes` result is a PDF (starts with `%PDF-`), JSON (`{` or
`[`) or raw data, or an error `!<code> <reason>`; `pdf_page_count` returns the count or an
error encoded as `2^64 - code` (`pdf_is_error`, `pdf_error_code`).

| export | result |
|---|---|
| `pdf_page_count(src, pw): U64` | number of pages |
| `pdf_info(src, pw): Bytes` | JSON `{pages, version, encrypted, recovered, objects, xmp, info: {Title, Author, ...}, boxes: [{media, crop, rotate}]}`; Info strings decoded (PDFDocEncoding / UTF-16BE / UTF-8) |
| `pdf_fonts(src, pw): Bytes` | JSON `[{name, type, embedded, pages: [1-based]}]`, one entry per font object |
| `pdf_attachments(src, pw): Bytes` | JSON `[{name, file, desc, mime, size, page}]`: the EmbeddedFiles name tree, then FileAttachment annotations (`page` 1-based) |
| `pdf_attachment(src, pw, index: U32): Bytes` | the decoded bytes of attachment `index` |
| `pdf_xmp(src, pw): Bytes` | the catalog's XMP metadata stream, decoded (empty when there is none) |
| `pdf_rewrite(src, pw, flags: U32): Bytes` | load and save (decrypts when encrypted) |
| `pdf_assemble(srcs, lens, spec, pw, flags: U32): Bytes` | a new document from pages of one or more documents (below) |
| `pdf_encrypt(src, pw, user, owner, p: U32, seed, flags: U32): Bytes` | load and save encrypted with AES-256 R6; `p` the permission bits as unsigned (0xFFFFFFFC = all), `seed` at least 32 random bytes from the caller |
| `pdf_is_error(r: U64): Bool`, `pdf_error_code(r: U64): U64` | for `pdf_page_count` |

`pdf_assemble`: `srcs` is the documents concatenated, `lens` their lengths as U32
little-endian, `spec` the output pages as U32 little-endian triples (document from 1, page
from 0, extra rotation in degrees, a multiple of 90). Merge = every page of every document;
split/extract/keep/remove/reorder/duplicate = the pages wanted in the order wanted; rotate =
every page with a rotation. The password applies to every input.

Write flags (rewrite, assemble, encrypt): `1` object streams + xref stream (ignored when
encrypting), `2` Flate-compress unfiltered streams, `4` strip metadata (Info and the
catalog's XMP), `8` keep the first document's other catalog entries (outlines, names,
AcroForm, ...) when assembling; by default an assembled document has a bare catalog, as
pdf-lib's `copyPages` into a new document does.

Error codes: 30 not a PDF, 31 no xref and no objects, 32 no catalog, 33 bad page tree, 34
filter, 35 password required or incorrect, 36 unsupported encryption, 37 argument out of
range, 38 too large, 39 malformed object, 55 attachment not found.

### From JavaScript

`tests/js/pdfwasm.mjs` wraps either wasm build (`dist/clever_pdf.wasm`, the LLVM route, is
the fast one; `dist/clever_pdf.direct.wasm` is the verified emitter's):

```js
import { loadPdfWasm } from "./tests/js/pdfwasm.mjs";
const pdf = loadPdfWasm("dist/clever_pdf.wasm");
pdf.pageCount(bytes);                                   // 12
pdf.info(bytes).info.Title;                             // "..."
const merged = pdf.assemble([a, b], [[1, 0, 0], [2, 0, 0], [2, 1, 90]], 1);
const unlocked = pdf.rewrite(locked, 1, "password");
const locked2 = pdf.encrypt(bytes, "user", "owner", 0xFFFFFFFC, crypto.getRandomValues(new Uint8Array(32)));
```

The ABI is clevertools' wasmcore.js one: `&Bytes` is `(ptr: i32, len: i64)` of a
`clv_bytes_new` buffer, a `Bytes` result a handle read with `clv_bytes_data`/`clv_bytes_len`
and freed with `clv_drop`, `U32` an i32, `U64` an i64 (BigInt).

### From C

`dist/clever_pdf.c` + `dist/clever_pdf.h`: one translation unit, no dependencies; results
are `clv_block *` handles (`clv_bytes_data`, `clv_bytes_len`, `clv_drop`).

## Limits and what is not done

- objects per document: the file's length + 4096, at most 2^21; heap ceiling 3.5 GiB
- not written: public-key security handlers, RC4/AES-128 output (AES-256 only), linearized
  output, object streams in encrypted output (allowed by the spec, kept simple here)
- not interpreted: content streams (text extraction, rendering), forms, annotations other
  than file attachments; their objects are copied faithfully
- assembling keeps per-page objects (annotations, links) but links to pages that are not in
  the output point at objects that are dropped (they become null), as pdf-lib leaves them
  dangling

## Layout

`src/` (flat package `pdf`): lex (tokenizer), filters, cryptprim (MD5, RC4, AES), crypt
(security handler), doc (xref, object table, recovery), load (documents, page tree),
write (serializer), ops (assemble), info (JSON reports), zsmall (small-input zlib encoder),
laws, api (exports), pdferr; inflate/deflate/checksum/errors vendored from clever-png
(VENDORED.md). src/sha256.clvr, src/sha512.clvr: SHA-256/512 from cleverlang lib/crypto, copied into the package so it has no dependencies.

## Changes

- 0.1.1: a trailer `/Root` naming the `/Pages` node instead of the catalog (seen in
  hand-repaired files without an xref) gave error 33 (bad page tree); now the catalog is
  found or synthesized as above, and a dangling `/Root` with an intact xref opens too
  (it gave error 32). 15 `root-*` corpus cases.

## Tests

`tests/run.sh` is the gate (its header lists the steps): obligations and proofs, the corpus
(tests/js/corpus.mjs, tests/py/corpus.py; no personal files), differential checks against
pdf.js and pdf-lib for both wasm builds (tests/js/check.mjs), qpdf when installed, ASan/UBSan
fuzzing (tests/c/fuzz.c), and dist/ being current. `tools/dist.sh` regenerates dist/.
Benchmarks: `../bench-clevertools/bench-pdf.mjs` (BENCHMARKS.md).
