# lib-pdf hill-climb (`perf/c2-lib-pdf`)

## Method

- Corpus: Blood's `gen_pdfs.py` (book_2000.pdf: 2,000 pages, 4,138 objects, 1.8 MB; merge_20: 20 x 50 pages).
- Driver: `media/pdf/tests/c/bench.c`. Wall times: EPYC 9B45 (Zen 5) VM, `taskset -c 2` under the shared lock,
  best of 60, clang -O3 -march=x86-64-v3. Instructions: M5 Max, retired per call (`/usr/bin/time -l`, 51 calls minus 1).
- Correctness: `tests/c/diff.c` compares every export of the new build with the ORIGINAL build, byte for byte, on
  the corpus and on mutated files; then the gate (strict TV, `@noabort`, 0 trap sites, proofs, pdf.js/pdf-lib checks
  of both wasm routes, ASan/UBSan fuzzing).

## Baseline (bad5ac5)

| workload | Zen 5 best | M5 insn/call |
|---|---:|---:|
| page count, 2,000 pages | 0.833 ms | 23.2 M |
| info | 1.102 ms | 30.3 M |
| fonts | 2.367 ms | 61.3 M |
| split 1-500 | 1.154 ms | 30.9 M |
| merge 20 x 50 | 1.473 ms | 29.6 M |
| save (classic xref) | 1.471 ms | 27.2 M |
| save (object streams) | 2.897 ms | 42.6 M |

Rival numbers are Blood's published ones (`BUILD.md`, EPYC 9554P, whole process, instructions:u): show-npages 1.34 M,
split 15.2 M, merge 16.8 M. No qpdf, mupdf, pdfium or blood binary is installed on either host, so they have NOT been
run here. bpdf's page count trusts `/Pages /Count`; ours walks and checks the tree.

## Log

1. **Token reads in registers, SIMD delimiter search** (lex.clvr, doc.clvr). Bottleneck: every token went through a
   40-byte array and byte loops. Page count 23.2 -> 15.4 M insn, 0.833 -> 0.762 ms. The fuzzer found two bugs on the
   way (tail of a buffer; `)` wrongly in the NEST table), both fixed before the commit.
