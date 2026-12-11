# Benchmarks

Markdown to HTML in Node v24.14.1 (V8), Apple Silicon, under the host lock (no other build,
test or benchmark running). Script: /Users/betterclever/projects/clever/bench-clevertools/bench-markdown.mjs
(`tools/heavy.sh node .../bench-markdown.mjs`; this table: the run right after the gate passed,
both in one hold of the host lock). The script times each function repeatedly for
at least 200 ms (400 ms on 10 MB), for 7 rounds (5 on 10 MB), rotating the order each round,
and reports the median ms per call.

- **Ours**: dist/clever_markdown.simd.wasm (C0, LLVM route: clang -O3 -msimd128) and
  dist/clever_markdown.wasm (C1, `clever wasm --direct`), through js/clever-markdown.mjs:
  a string in and a string out, so the UTF-8 encode into wasm memory and the decode of the
  result are included, just as `marked.parse` takes and returns strings.
- **Rivals**: marked 15.0.7 (`marked.parse`, its defaults: GFM on), which is what
  clevertools uses, and commonmark.js 0.31.2 (the reference).
- **Inputs**: README is commonmark.js's README.md (13.8 KB). 1 MB and 10 MB are the
  CommonMark spec text (commonmark-spec 0.31.2 spec.txt, 205 KB) followed by a repeated GFM
  block (a table with alignments, task lists, strikethrough, extended autolinks, emphasis,
  links, a block quote with a list, a fenced code block), cut at a paragraph boundary.
- **Checked before timing**: our CommonMark output is byte for byte commonmark.js's on all
  three inputs, for both builds. On the GFM block repeated 20 times, our GFM output has the
  same number of tables, `th`/`td` cells, task checkboxes, `<del>`, links, code elements and
  list items as marked's. The HTML is not identical to marked's, which does not follow the
  reference renderer (README.md).

| input | C0 GFM | C1 GFM | marked GFM | C0 CM | C1 CM | commonmark.js | marked/C0 | marked/C1 | cmjs/C0 (CM) | cmjs/C1 (CM) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| README (13.8 KB) | 0.14 | 0.18 | 0.77 | 0.11 | 0.13 | 0.31 | 5.49x | 4.22x | 2.92x | 2.35x |
| 1 MB | 10.6 | 12.3 | 66.9 | 6.64 | 9.88 | 40.2 | 6.30x | 5.44x | 6.05x | 4.07x |
| 10 MB | 90.3 | 126 | 658 | 62.8 | 83.5 | 351 | 7.29x | 5.21x | 5.59x | 4.20x |

Times are in ms. Ratios are rival time over ours (above 1 means we are faster). GFM columns
use `{ gfm: true }`. CM columns are CommonMark only (no flags).

## Wins

- The target was at least 3x marked. Both builds reach it at every size: 5.5x to 7.3x for the
  LLVM build and 4.2x to 5.4x for the direct build.
- Throughput in GFM mode is about 116 MB/s (C0, 10 MB), against 16 MB/s for marked.
- The pathological inputs run in linear time (tests/js/pathological.mjs: 7 to 110 ns per byte, about
  the same at 1x and 10x input size). commonmark.js is quadratic on several of them (`- - - … x`, cmark
  issue #389). marked was not measured on them.

## Losses and limits

- **The direct build is 15 to 40% slower** than the LLVM build (C1 against C0). Both beat
  marked, but the gap to the LLVM route is real.
- **GFM mode costs about 30 to 60%** over CommonMark mode (10.6 against 6.64 ms on 1 MB). The
  extended autolink post-pass scans every text byte for `w`, `:` and `@`, and table rows are
  scanned twice (cell count, then render). Neither has been optimized.
- **Small documents gain the least** (README: 5.5x). Fixed per-call costs (encoding into wasm
  memory, decoding the output) weigh more at that size. They are still well below 0.1 ms.
- The output is not marked's: swapping libraries changes clevertools' HTML in small ways
  (whitespace between table tags, the order of the checkbox attributes, emphasis edge
  cases). It is the CommonMark reference renderer's HTML.
- Only Node (V8) was measured, not browsers.
