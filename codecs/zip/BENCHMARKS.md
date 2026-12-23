# Benchmarks

clever-zip against **fflate 0.8.2** (`zipSync`, `unzipSync`, `gzipSync`, `gunzipSync`), the
library clevertools uses today, in **Node v24.14.1 (V8), wasm, one thread**, Apple Silicon
(M-series laptop shared with other sessions; every timing run held the host lock,
`tools/heavy.sh`, so no build or test ran beside it).

> The tables below were measured before the inflater and the parser were replaced (0.4.3, VENDORED.md)
> and have not been measured again. Sizes and native times changed at every level; entries under about
> 1 KB take up to 2 us longer to compress than before.

## Method

- Script: `bench-clevertools/bench-zip.mjs` (`node bench-zip.mjs` for the full run below,
  `--quick` for 3 rounds, `--only=zip|unzip|gzip`). Module: `dist/clever_zip.wasm` (the LLVM
  route, clang -O3 -msimd128), loaded with `lib.mjs` `cmod` (bump allocator, no imports).
- Times are **medians of 7 rotating rounds** of at least 200 ms each (`lib.mjs` `race`).
  Ratios are **fflate time / Clever time** (above 1: Clever is faster). Sizes in KB.
- Clever's times include copying inputs into wasm memory and outputs out of it (what a page
  pays). For unzip, "views" returns subarrays of wasm memory instead of copies, and "core" is
  the extraction loop alone.
- Every output is checked before timing: Clever's archives are read by fflate and fflate's
  by Clever, both byte for byte equal to the inputs; same for gzip.
- Sets (all files from `bench-clevertools/data`, no personal files): documents (text 4 MB, C
  source 1.4 MB, JSON 3.9 MB); photos (4 JPEGs, 10.2 MB); mixed (both plus 6 MB raw RGB
  pixels); source tree (400 files of 1-8 KB cut from the C source).
- Same level number on both sides. Clever's levels 1..9 were calibrated against fflate's
  (VENDORED.md): its archives are smaller at every level and set below, so "same level" is
  not a speed-for-size trade.

## Results (full run, 2026-12-11)

## zip (fflate zipSync, level per row; clevertools' default is 6)
| set | level | Clever ms / KB | fflate ms / KB | fflate/Clever | size Clever/fflate |
|---|---:|---:|---:|---:|---:|
| documents (text 4 MB, C 1.4 MB, JSON 3.9 MB) | 1 | 55.9 / 1995.2 | 85.4 / 2213.7 | 1.53x | 0.901 |
| documents (text 4 MB, C 1.4 MB, JSON 3.9 MB) | 6 | 86.3 / 1908.4 | 139 / 1936.5 | 1.61x | 0.985 |
| documents (text 4 MB, C 1.4 MB, JSON 3.9 MB) | 9 | 111 / 1890.1 | 174 / 1933.5 | 1.57x | 0.978 |
| photos (4 JPEGs, 10.2 MB) | 1 | 83.9 / 9493.1 | 158 / 9500.4 | 1.89x | 0.999 |
| photos (4 JPEGs, 10.2 MB) | 6 | 88.4 / 9493.0 | 170 / 9497.9 | 1.92x | 0.999 |
| photos (4 JPEGs, 10.2 MB) | 9 | 91.0 / 9492.8 | 179 / 9497.9 | 1.97x | 0.999 |
| mixed (all of the above + raw RGB 6 MB) | 1 | 224 / 16108.7 | 398 / 16343.6 | 1.78x | 0.986 |
| mixed (all of the above + raw RGB 6 MB) | 6 | 246 / 16018.2 | 430 / 16061.1 | 1.75x | 0.997 |
| mixed (all of the above + raw RGB 6 MB) | 9 | 276 / 15999.7 | 467 / 16058.1 | 1.69x | 0.996 |
| source tree (400 files of 1-8 KB) | 1 | 13.4 / 452.6 | 27.8 / 478.7 | 2.08x | 0.946 |
| source tree (400 files of 1-8 KB) | 6 | 17.6 / 435.6 | 30.5 / 451.9 | 1.73x | 0.964 |
| source tree (400 files of 1-8 KB) | 9 | 21.4 / 433.9 | 33.8 / 451.8 | 1.58x | 0.960 |

## unzip (fflate unzipSync) of fflate's level-6 archive: every entry inflated and (Clever) CRC-checked
| set | input KB | out MB | Clever ms | Clever views ms | Clever core ms | fflate ms | fflate/Clever | fflate/Clever views |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| documents (text 4 MB, C 1.4 MB, JSON 3.9 MB) | 1936.5 | 9.3 | 8.26 | 8.00 | 7.89 | 20.4 | 2.46x | 2.54x |
| photos (4 JPEGs, 10.2 MB) | 9497.9 | 9.9 | 27.2 | 27.0 | 26.5 | 66.8 | 2.46x | 2.48x |
| mixed (all of the above + raw RGB 6 MB) | 16061.1 | 25.4 | 59.4 | 58.5 | 58.8 | 126 | 2.12x | 2.16x |
| source tree (400 files of 1-8 KB) | 451.9 | 1.8 | 3.39 | 3.21 | 3.16 | 6.00 | 1.77x | 1.87x |

## gzip / gunzip (fflate gzipSync / gunzipSync), one member
| input | level | Clever gzip ms / KB | fflate gzip ms / KB | fflate/Clever | Clever gunzip ms | fflate gunzip ms | fflate/Clever |
|---|---:|---:|---:|---:|---:|---:|---:|
| text 4 MB | 6 | 51.0 / 1048.5 | 64.9 / 1069.3 | 1.27x | 4.31 | 10.6 | 2.46x |
| text 4 MB | 9 | 66.5 / 1039.4 | 71.4 / 1068.1 | 1.07x | 4.34 | 10.6 | 2.45x |
| JSON 3.9 MB | 6 | 22.6 / 623.5 | 52.6 / 627.1 | 2.33x | 2.64 | 6.27 | 2.37x |
| JSON 3.9 MB | 9 | 26.9 / 617.2 | 62.2 / 626.6 | 2.32x | 2.67 | 6.28 | 2.35x |
| photo JPEG 8.4 MB | 6 | 68.6 / 8044.6 | 117 / 8049.4 | 1.71x | 23.0 | 56.8 | 2.47x |
| photo JPEG 8.4 MB | 9 | 72.7 / 8044.6 | 126 / 8049.4 | 1.73x | 23.6 | 57.1 | 2.41x |
| raw RGB 6 MB | 6 | 71.9 / 4616.7 | 100 / 4626.6 | 1.39x | 24.7 | 41.0 | 1.66x |
| raw RGB 6 MB | 9 | 72.0 / 4616.7 | 100 / 4626.6 | 1.39x | 24.5 | 41.0 | 1.68x |

## Targets

| target | result |
|---|---|
| unzip >= 1.3x fflate | **met**: 1.77x (400 small files) to 2.46x (copying outputs out) |
| zip >= fflate speed at <= size, same level | **met** at levels 1, 6, 9 on every set: 1.53x to 2.08x faster, 0.901 to 0.999 of fflate's size |
| gzip (not a target) | faster everywhere, 1.07x (text, level 9) to 2.33x (JSON); gunzip 1.66x to 2.47x |

## Losses and limits

- **Text at level 9 is close**: gzip 1.07x, zip of documents 1.57x mostly from JSON. On
  English text at level 9 the encoder does more work for a 2.7% smaller output; a caller
  who wants fflate's level-9 size can use level 6 (1048.5 KB vs fflate's 1068.1 KB at 9) and
  be 1.40x faster.
- **Raw RGB gunzip is the smallest decode win** (1.66x): pixel data is mostly short matches
  and literals, where the inflater's multi-literal entries help least.
- **JPEGs barely compress** (size ratio 0.999): both sides spend the time on Huffman-coding
  literals; the speedup there is Clever's encoder throughput, not better compression.
  Level 0 (stored) is the right choice for already-compressed files and is what
  `zipWriteEntry` falls back to whenever deflate would not shrink an entry.
- **Workspace**: writing needs a 1,211 KB workspace (fflate allocates internally per call);
  reading needs 58 KB. These are caller-owned and reused across entries.
- **Single thread**, like fflate's sync API; neither side used workers.
- Not measured here: the `--direct` wasm (`dist/clever_zip.direct.wasm`, Clever's verified
  emitter, no SIMD); it is checked for correctness by the gate but slower than the LLVM route
  (as in clever-png).
- **Native C** was used only as a development aid (`bench/c/dbench.c`); all numbers above are
  wasm in Node.
