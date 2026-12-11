# Benchmarks

clever-pdf (dist/clever_pdf.wasm: `clever wasm` LLVM route, clang -O3 -msimd128) against
pdf-lib 1.17.1, the library clevertools' PDF tools use, in Node 24 (V8). Host: Apple
Silicon macOS shared with ~10 other agents; every timing run holds the host lock
(tools/heavy.sh).

## Method

`/Users/betterclever/projects/clever/bench-clevertools/bench-pdf.mjs`:

    cd /Users/betterclever/projects/clever/clever-pdf
    CLEVERLANG=/Users/betterclever/projects/clever/cleverlang \
      tools/heavy.sh node ../bench-clevertools/bench-pdf.mjs $PWD/dist/clever_pdf.wasm

- inputs generated in the script with pdf-lib (deterministic): S = 3 pages of text, M = 120
  pages, L = 200 pages each drawing one of three JPEGs from bench-clevertools/data (9.9 MB),
  plus bash's manual /usr/share/doc/bash/bashref.pdf (pdfTeX, 527 KB, object streams) as a
  file pdf-lib did not write
- both sides start from bytes and end with bytes; pdf-lib `load(..., {updateMetadata:
  false})` + `save()` (object streams on by default) vs the matching clever export with
  flag 1 (object streams + xref stream)
  - load+save: `pdf_rewrite(src, 1)`
  - extract half: pdf-lib `copyPages` of the first half into `PDFDocument.create()` vs
    `pdf_assemble` of those pages
  - rotate all 90: pdf-lib `setRotation` on every page vs `pdf_assemble` with rotation 90
    and flag 9 (keep the catalog)
  - strip metadata: delete the Info entries and catalog /Metadata vs `pdf_rewrite(src, 5)`
  - merge 10x: 10 copies merged with `copyPages` vs one `pdf_assemble`
- before timing, every output of both sides is loaded by pdf-lib and must have the expected
  page count (and rotation 90 for rotate); the differential suite (tests/js/check.mjs)
  checks page sizes, rotation and text through pdf.js on the corpus separately
- `race()`: 7 rounds of >= 150 ms per contender, order rotated each round, median per call;
  ratio = pdf-lib time / clever time (> 1: clever is faster)

## Results (2026-12-11, final build)

| case | input | pdf-lib | clever | ratio |
|---|---|---|---|---|
| load+save | S 3 pages (4 KB) | 0.25 ms | 0.03 ms | 7.62x |
| extract half | S 3 pages (4 KB) | 0.31 ms | 0.04 ms | 8.45x |
| rotate all 90 | S 3 pages (4 KB) | 0.26 ms | 0.04 ms | 6.10x |
| strip metadata | S 3 pages (4 KB) | 0.28 ms | 0.03 ms | 8.49x |
| load+save | M 120 pages (139 KB) | 17.3 ms | 2.42 ms | 7.16x |
| extract half | M 120 pages (139 KB) | 11.0 ms | 1.34 ms | 8.18x |
| rotate all 90 | M 120 pages (139 KB) | 16.4 ms | 2.72 ms | 6.00x |
| strip metadata | M 120 pages (139 KB) | 18.8 ms | 2.35 ms | 7.99x |
| load+save | L 200 pages + images (9903 KB) | 34.8 ms | 5.23 ms | 6.65x |
| extract half | L 200 pages + images (9903 KB) | 33.9 ms | 4.18 ms | 8.12x |
| rotate all 90 | L 200 pages + images (9903 KB) | 39.2 ms | 6.11 ms | 6.42x |
| strip metadata | L 200 pages + images (9903 KB) | 38.7 ms | 5.32 ms | 7.27x |
| load+save | bashref.pdf (pdfTeX) (527 KB) | 25.5 ms | 0.67 ms | 38.00x |
| extract half | bashref.pdf (pdfTeX) (527 KB) | 15.8 ms | 0.55 ms | 28.60x |
| rotate all 90 | bashref.pdf (pdfTeX) (527 KB) | 22.9 ms | 0.79 ms | 28.83x |
| strip metadata | bashref.pdf (pdfTeX) (527 KB) | 24.1 ms | 0.64 ms | 37.97x |
| merge 10 x | S 3 pages (42 KB) | 3.62 ms | 0.71 ms | 5.12x |
| merge 10 x | M 120 pages (1393 KB) | 199 ms | 26.3 ms | 7.55x |

Worst case 5.12x (merge 10 x 3-page files), best 38x (bashref.pdf load+save). The target
(>= 3x on every op) holds everywhere measured.

## Where the time goes, wins and losses

- Wins are largest on files pdf-lib did not write (bashref.pdf, 28-38x): pdf-lib parses every
  object into JS objects and re-serializes them; clever-pdf scans objects lazily, copies
  stream data as bytes, and re-tokenizes only dictionaries and arrays.
- The fixed cost per call dominates small files (S: 30-40 us). Before the final round of work
  rotate S was 2.89x: profiling showed deflate's 335 KB workspace setup (memset + hash heads)
  for tiny object streams and repeated dictionary scans in page-tree flattening. Fixes: a
  small-input zlib encoder (src/zsmall.clvr, fixed Huffman, greedy, < 16 KB inputs), one-pass
  multi-key dictionary reads (`dictGetMany`), a byte-level nested-value skipper. 120-page page
  count went 1.24 ms -> 0.26 ms, small rotate 97 us -> 54 us (micro-benchmarks, unlocked).
- Loss (size, not speed): small object streams compressed with the fixed-Huffman encoder are
  a few percent larger than zlib level 6 would make them; streams >= 16 KB use the full
  encoder (vendored clever-png deflate, level 6).
- Loss: the `--direct` wasm (verified emitter) is slower than the LLVM route. Spot check
  (out/micro3.mjs on the 120-page corpus file, not under the lock): page count 1157 vs 166 us
  (7x), rewrite with object streams 2359 vs 1590 us (1.5x), rotate 4014 vs 1903 us (2.1x).
  Against pdf-lib the direct build would still clear 3x on most cases but this was not
  measured under the lock; ship the LLVM build.
- Not benchmarked: encryption/decryption against @cantoo/pdf-lib (correctness is checked in
  tests/js/check.mjs; AES-256 R6 key derivation dominates small files by design: 64+ rounds
  of SHA-256/384/512).
- Output size: clever writes only reachable objects with object streams, so its outputs are
  usually smaller than pdf-lib's (which keeps unreachable objects); not part of the ratio.

## History

| build | worst case | ratio |
|---|---|---|
| first optimized build | rotate S | 2.89x |
| skipNested + dictGetMany + zsmall | merge 10x S | 6.17x worst on that run; 5.86x (load+save M) |
| final (this table) | merge 10x S | 5.12x |
