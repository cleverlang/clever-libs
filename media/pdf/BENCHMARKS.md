# Benchmarks

clever-pdf (dist/clever_pdf.wasm: `clever wasm` LLVM route, clang -O3 -msimd128) against
pdf-lib 1.17.1, the library clevertools' PDF tools use, in Node 24 (V8). Host: Apple
Silicon macOS shared with ~10 other agents; every timing run holds the host lock
(tools/heavy.sh).

## Method

`/Users/betterclever/projects/clever/bench-clevertools/bench-pdf.mjs`:

    cd /Users/betterclever/projects/clever/clever-pdf
    CLEVERLANG=/Users/betterclever/projects/clever/cleverlang \
      tools/heavy.sh node ../bench-clevertools/bench-pdf.mjs $PWD/out/dist/clever_pdf.wasm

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

## Results (2026-12-11, re-run under the host lock right after the gate passed, same build)

| case | input | pdf-lib | clever | ratio |
|---|---|---|---|---|
| load+save | S 3 pages (4 KB) | 0.28 ms | 0.04 ms | 7.98x |
| extract half | S 3 pages (4 KB) | 0.28 ms | 0.04 ms | 7.36x |
| rotate all 90 | S 3 pages (4 KB) | 0.27 ms | 0.05 ms | 5.87x |
| strip metadata | S 3 pages (4 KB) | 0.36 ms | 0.04 ms | 9.76x |
| load+save | M 120 pages (139 KB) | 18.1 ms | 2.32 ms | 7.79x |
| extract half | M 120 pages (139 KB) | 11.3 ms | 1.42 ms | 7.95x |
| rotate all 90 | M 120 pages (139 KB) | 15.4 ms | 2.48 ms | 6.24x |
| strip metadata | M 120 pages (139 KB) | 16.6 ms | 2.07 ms | 8.00x |
| load+save | L 200 pages + images (9903 KB) | 37.7 ms | 5.20 ms | 7.25x |
| extract half | L 200 pages + images (9903 KB) | 33.5 ms | 4.02 ms | 8.35x |
| rotate all 90 | L 200 pages + images (9903 KB) | 37.3 ms | 5.82 ms | 6.41x |
| strip metadata | L 200 pages + images (9903 KB) | 39.8 ms | 5.01 ms | 7.95x |
| load+save | bashref.pdf (pdfTeX) (527 KB) | 24.5 ms | 0.63 ms | 38.98x |
| extract half | bashref.pdf (pdfTeX) (527 KB) | 16.4 ms | 0.54 ms | 30.52x |
| rotate all 90 | bashref.pdf (pdfTeX) (527 KB) | 24.7 ms | 0.79 ms | 31.13x |
| strip metadata | bashref.pdf (pdfTeX) (527 KB) | 25.4 ms | 0.66 ms | 38.77x |
| merge 10 x | S 3 pages (42 KB) | 4.02 ms | 0.70 ms | 5.77x |
| merge 10 x | M 120 pages (1393 KB) | 196 ms | 25.3 ms | 7.74x |

Worst case 5.77x (merge 10 x 3-page files), best 39x (bashref.pdf load+save). The previous
run of the same code measured 5.12x worst and 38.0x best; run-to-run spread on this shared
host is about 10%. The target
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
| final, first run | merge 10x S | 5.12x |
| final, re-run (this table) | merge 10x S | 5.77x |
