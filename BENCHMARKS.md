# Benchmarks

Every number here is from `bench/run.sh` at commit `ee01a30` (raw output:
`bench/results/2026-12-11-ee01a30.txt`). Wins, ties and losses are all listed. Ratios are
rival time / Clever time: above 1 means Clever is faster.

**Rerun after the encoder fix** (4-symbol simple prefix codes wrote the wrong tree-select
bit; see README "Tests"): the same `bench/run.sh`, raw output
`bench/results/2026-12-11-encfix.txt`. The fix touches only 4-symbol simple codes, so every
stream size in the tables below is unchanged. Decode ratios against brotli-wasm in that run:
text 4 MB 1.20x (q5) / 1.09x (q11), C source 1.27x / 1.23x, JSON 3.9 MB 1.29x / 1.11x,
JSON 64 KB 1.73x / 1.09x, JSON 8 KB 1.98x / 1.97x: the target still holds on every row.
Encoding was slower in absolute terms in that run for every implementation (the host was
busier: Clever text 4 MB q4 89.1 ms, brotli-wasm 114 ms), and Clever stayed faster than
brotli-wasm on every row (1.13x to 3.80x). Native decode against libbrotlidec: 0.80 to 0.95,
as before.

## Method

- **Host:** Apple M5 Max (macOS), one thread, in process. Each harness ran under the host
  lock (`tools/heavy.sh`), so no other build, test or benchmark ran at the same time; the
  host carried other sessions' light work (load average 18.6 when the run was queued, 4.5
  at the end, on 18 cores).
- **Compiler:** cleverlang `perf/register-records` `ab905eeb`, `clever` sha256
  `ac8d728d5f16...`, strict translation validation. dist/ as committed.
- **Inputs** (`bench-clevertools/data/`): `big4m.txt` (4 MB of English text), `text-c.txt`
  (1.4 MB of C source), `data.json` (3.9 MB of JSON records) and its first 64 KB and 8 KB.
- **Streams to decode** come from Google's encoder (Node's zlib, brotli 1.x; libbrotlienc
  1.2.1 natively) at window 22.
- **Node (V8) wasm:** Node v24.14.1, `bench-clevertools/bench-brotli.mjs`. Clever's two
  builds: `clever_brotli.wasm` (`clever wasm --direct`) and `clever_brotli.llvm.wasm` (the
  LLVM route, clang -O3 -msimd128), loaded with `lib.mjs`'s `cmod`. Rivals, the packages
  clevertools can use: **brotli-wasm 3.0.1** (the Rust `brotli` crate compiled to wasm; not
  Google's C), and **brotli 2.2.0** (npm; a pure-JS decoder, and Google's C encoder through
  emscripten). Node's own zlib (native C, not available in browsers) is shown for reference.
  Timing: `race()`, 7 rounds (5 for encoding) of about 150 ms per implementation, order
  rotating each round; the value is the median ms per call. Every decoder's output is
  compared byte for byte with the input before timing; every encoder's stream is decoded by
  Node's zlib to the input before timing.
- **Native:** `bench/c/dbench.c`, `dist/clever_brotli.c` against Homebrew libbrotlidec 1.2.1,
  both clang -O3 -mcpu=native; 9 rounds of at least 100 ms, alternating, median.
- **Ties:** reruns move rows by about ±5% (the small inputs' rows more: they are tens of
  microseconds).

## Decoding in Node (V8 wasm), median ms per call

The target was to decode at least as fast as brotli-wasm: met on every row (1.10x to 1.99x).

| input | quality | stream KB | Clever direct ms | Clever LLVM ms | brotli-wasm ms | brotli (JS) ms | node zlib (native) ms | brotli-wasm / Clever | brotli-JS / Clever |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| text 4 MB (book) | 5 | 912.2 | 8.02 | 7.79 | 9.43 | 26.7 | 5.53 | 1.21x | 3.43x |
| text 4 MB (book) | 11 | 784.2 | 7.90 | 7.82 | 8.62 | 23.8 | 5.27 | 1.10x | 3.04x |
| C source 1.4 MB | 5 | 194.3 | 1.99 | 1.92 | 2.43 | 6.74 | 1.32 | 1.27x | 3.52x |
| C source 1.4 MB | 11 | 145.5 | 1.97 | 1.93 | 2.37 | 6.14 | 1.34 | 1.23x | 3.18x |
| JSON 3.9 MB | 5 | 508.9 | 4.86 | 4.76 | 6.16 | 18.0 | 3.46 | 1.30x | 3.79x |
| JSON 3.9 MB | 11 | 399.3 | 6.00 | 6.03 | 6.65 | 18.0 | 4.42 | 1.11x | 3.01x |
| JSON 64 KB | 5 | 8.8 | 0.08 | 0.08 | 0.14 | 0.35 | 0.05 | 1.73x | 4.49x |
| JSON 64 KB | 11 | 7.1 | 0.11 | 0.11 | 0.12 | 0.35 | 0.08 | 1.11x | 3.24x |
| JSON 8 KB | 5 | 1.2 | 0.01 | 0.01 | 0.02 | 0.14 | 0.01 | 1.99x | 11.74x |
| JSON 8 KB | 11 | 1.1 | 0.02 | 0.01 | 0.03 | 0.17 | 0.01 | 1.96x | 11.80x |

Losses: native Node zlib (Google's C, not available in a browser) is 1.3x to 1.6x faster
than Clever's wasm. The two Clever builds are within 3% of each other.

## Encoding in Node (V8 wasm), window 22

Clever's encoder at quality q against the rivals at the same q. Clever is faster than
brotli-wasm on every row (1.35x to 4.39x) and its streams are smaller on every row.
Against Google's encoder (emscripten): Clever is faster on every row where that encoder
gives a valid stream (1.78x to 22x), and smaller on every row but one: **text 4 MB at
quality 1, 1190.4 KB against 1163.1 KB (+2.3%)**. At qualities 2 and 3 the emscripten
build of the `brotli` package gives streams that do not decode (its output buffer is the
input's size + 1 KB), so there is nothing to compare.

| input | quality | Clever ms | brotli-wasm ms | brotli (emscripten) ms | Clever KB | brotli-wasm KB | emscripten KB | brotli-wasm / Clever time | emscripten / Clever time |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| text 4 MB (book) | 0 | 23.1 | 69.6 | 339 | 1217.8 | 1695.7 | 1247.9 | 3.02x | 14.72x |
| text 4 MB (book) | 1 | 22.7 | 66.7 | 45.3 | 1190.4 | 1663.5 | 1163.1 | 2.94x | 2.00x |
| text 4 MB (book) | 2 | 30.4 | 59.9 | invalid stream | 1060.1 | 1072.3 | - | 1.97x | - |
| text 4 MB (book) | 3 | 46.6 | 62.8 | invalid stream | 971.1 | 1051.4 | - | 1.35x | - |
| text 4 MB (book) | 4 | 64.1 | 98.6 | 114 | 941.6 | 1016.4 | 977.5 | 1.54x | 1.78x |
| JSON 3.9 MB | 0 | 12.7 | 36.5 | 246 | 553.8 | 885.7 | 803.8 | 2.87x | 19.36x |
| JSON 3.9 MB | 1 | 13.2 | 36.7 | 33.0 | 569.5 | 819.2 | 589.2 | 2.79x | 2.51x |
| JSON 3.9 MB | 2 | 19.9 | 47.2 | invalid stream | 496.2 | 595.1 | - | 2.37x | - |
| JSON 3.9 MB | 3 | 33.0 | 50.0 | invalid stream | 484.5 | 566.8 | - | 1.52x | - |
| JSON 3.9 MB | 4 | 48.8 | 75.9 | 626 | 491.6 | 556.3 | 507.2 | 1.56x | 12.83x |
| JSON 64 KB | 0 | 0.21 | 0.62 | 4.48 | 9.5 | 15.6 | 15.2 | 2.97x | 21.60x |
| JSON 64 KB | 1 | 0.21 | 0.61 | 0.48 | 9.5 | 14.2 | 10.1 | 2.98x | 2.34x |
| JSON 64 KB | 2 | 0.30 | 1.32 | 6.66 | 8.6 | 9.3 | 9.4 | 4.39x | 22.09x |
| JSON 64 KB | 3 | 0.41 | 1.35 | 7.20 | 8.3 | 9.0 | 9.0 | 3.32x | 17.68x |
| JSON 64 KB | 4 | 0.54 | 1.55 | 10.8 | 8.2 | 8.7 | 8.8 | 2.88x | 20.15x |

Quality 4 on JSON 3.9 MB gives a slightly larger stream than quality 3 (491.6 against
484.5 KB): the 8-way buckets find longer but farther matches that the score accepts.

Over the gate's 49-file corpus (`tests/run.sh`, step "encoding", window 22), Clever's
streams against libbrotlienc 1.2.1's at the same quality, total size: q0 0.91, q1 1.00,
q2 1.00, q3 0.99, q4 0.99 (and 0.88 / 0.97 / 1.02 / 1.02 / 1.03 on the ASan subset). The
small files of that corpus are where libbrotlienc's static dictionary and block
splitting help, and where Clever is up to 1% larger at q2.

Clever's encoder does no block splitting, context modelling or static dictionary
matching, so it does not compete with qualities 5..11 on size.

## Decoding natively (C), MB/s of output

A loss: libbrotlidec is faster natively, by 5% to 20%.

| input | quality | Clever MB/s | libbrotlidec MB/s | libbrotlidec / Clever time |
|---|---:|---:|---:|---:|
| big4m.txt | 1 | 532.5 | 618.9 | 0.86 |
| big4m.txt | 5 | 665.0 | 767.5 | 0.87 |
| big4m.txt | 11 | 677.9 | 811.1 | 0.84 |
| text-c.txt | 1 | 662.6 | 790.9 | 0.84 |
| text-c.txt | 5 | 943.2 | 1117.6 | 0.84 |
| text-c.txt | 11 | 992.8 | 1130.4 | 0.88 |
| data.json | 1 | 779.8 | 972.3 | 0.80 |
| data.json | 5 | 1123.1 | 1226.5 | 0.92 |
| data.json | 11 | 904.3 | 954.9 | 0.95 |

Clever checks more than libbrotlidec at no cost to safety (every index is bounded and
proven, no trap site is left), and its one-shot API needs the whole stream; libbrotlidec's
hand-tuned bit reader and copy loops are still ahead in native code. In wasm the picture
reverses against brotli-wasm (above).
