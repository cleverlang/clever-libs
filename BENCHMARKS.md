# Benchmarks

Measured on 2026-11-24 on an Apple M5 Max (macOS, arm64). Every win, tie and loss is
listed, nothing is left out. The raw per-round times are in `bench/results/`. To
regenerate: `bench/run.sh 15 20` (native), `bench/wasm/run.sh 15 20` (Wasm), and
`bench/report.py FILE.json`.

## Method

- **Native.** `dist/clever_utf8.c` is compiled with `clang -O3 -mcpu=native` (Apple clang
  21). simdutf 9.4.0 is **built from its source release with the same clang and flags**
  (`deps/simdutf`). It selects its `arm64` NEON kernel. The Rust crates (simdutf8 0.1.5,
  base64-simd 0.8.0, base64 0.22.1) are built in release mode with fat LTO and
  `-C target-cpu=native` (rustc 1.98.1). simdutf8 uses NEON and base64-simd uses NEON.
  All of them are called through the same C++ harness (`bench/c/bench.cpp`). Every
  output is checked against Clever's before timing.
- **Paired rounds.** There are 15 rounds, and each implementation runs each workload for
  about 20 ms per round. The order is shuffled every round. The **speedup** is the median
  over rounds of (baseline ns / Clever ns) from the same round; above 1, Clever is faster.
  - **Win:** speedup ≥ 1.03 and Clever faster in at least 12 of 15 rounds.
  - **Loss:** speedup ≤ 0.97 and Clever slower in at least 12 of 15 rounds.
  - **Tie:** anything else.
- **GB/s.** Gigabytes per second of the workload's UTF-8 text. For UTF-16 and UTF-32
  input this is the same text in UTF-8, so every row of a corpus shares one denominator.
  Base64 rows use the size of the Base64 text.
- **Corpora** (`bench/corpus.py`): synthetic, deterministic, word-structured text per
  script (ascii, latin, cyrillic, greek, arabic, cjk, emoji, mixed). Each file is cut at a
  character boundary to at most 64 B, 4 KiB, 64 KiB or 1 MiB. Base64 inputs are random
  bytes.
- **Like for like.**
  - Transcoders: all validate. Clever also checks the output capacity on every call;
    simdutf's `convert_*` functions trust the caller's buffer.
  - Base64 decode: Clever is strict (RFC 4648, no whitespace). It is compared with
    simdutf's `base64_to_binary_safe` in `last_chunk_handling_options::strict` (which
    also skips whitespace, none present here), base64-simd's `STANDARD`, and the base64
    crate's `STANDARD`.
- **Wasm.** Run under Node v24.14.1 with `node --no-maglev`.
  - The reference column is `dist/clever_utf8.wasm` (`clever wasm --direct`, SIMD128
    kept).
  - `clever-llvm` is Clever's LLVM route (`clever wasm`, `-msimd128`).
  - The Rust crates are built for `wasm32-unknown-unknown` with `+simd128`.
  - simdutf has no Wasm SIMD kernel, so it is not in the Wasm tables.
  - The `node … (native)` rows are Node's built-ins, which are native C++ (simdutf
    inside Node), **not Wasm**. They are given as context and include the cost of making
    a JS string or Buffer.

## Summary: native

| workload | vs | win | tie | loss |
|---|---|---|---|---|
| utf8-validate | simdutf | 8 | 21 | 3 |
| utf8-validate | simdutf8 | 8 | 16 | 8 |
| utf8-to-utf16le | simdutf | 16 | 5 | 11 |
| utf16le-to-utf8 | simdutf | 12 | 2 | 18 |
| utf8-to-utf32 | simdutf | 9 | 1 | 22 |
| utf32-to-utf8 | simdutf | 14 | 1 | 17 |
| latin1-to-utf8 | simdutf | 5 | 1 | 2 |
| utf8-to-latin1 | simdutf | 5 | 0 | 3 |
| base64-encode | simdutf | 0 | 0 | 4 |
| base64-encode | base64-simd | 0 | 3 | 1 |
| base64-encode | base64 | 3 | 0 | 1 |
| base64-decode | simdutf | 1 | 0 | 3 |
| base64-decode | base64-simd | 4 | 0 | 0 |
| base64-decode | base64 | 4 | 0 | 0 |
| **all** | | **89** | **50** | **93** |

Clever against simdutf at 64 KiB and 1 MiB (the rows below give every size):

- **Wins:**
  - UTF-8 → UTF-16: CJK 1.23–1.26×, Latin 1.28–1.31×, ASCII 1.06–1.08×.
  - UTF-16 → UTF-8: CJK 1.13–1.17×.
  - UTF-8 → UTF-32: ASCII and Latin, 1.24–1.62×.
  - UTF-32 → UTF-8: ASCII 1.29–1.30×.
  - UTF-8 → Latin-1: Latin text 2.45–2.71×.
  - Latin-1 → UTF-8: ASCII 1.19–1.24×.
  - Most rows at 64 B, where Clever's call overhead is smaller.
- **Ties:** UTF-8 validation (0.95–0.98×, 14–15 GB/s on non-ASCII text); UTF-16 → UTF-8 on
  ASCII.
- **Losses:**
  - UTF-16 and UTF-32 → UTF-8 for 2-byte scripts (Cyrillic, Greek, Arabic): about
    0.5×.
  - UTF-8 → UTF-32 on CJK (0.80×) and on the 2-byte scripts.
  - Emoji and mixed text going to UTF-8: surrogate pairs and 4-byte code points take the
    scalar path, 0.34–0.61×.
  - UTF-8 → Latin-1 on ASCII (0.62–0.92×).
  - Base64 against simdutf: about 0.5× encode, 0.66× decode.
- **Mixed by size:** the Latin rows of UTF-16/UTF-32/Latin-1 → UTF-8 win at 1 MiB and lose
  at 64 KiB.
- **Other baselines:** level with base64-simd on encode, ahead of it on decode (4 of 4),
  and about 2× faster than the base64 crate.

## Summary: WebAssembly

| workload | vs | win | tie | loss |
|---|---|---|---|---|
| utf8-validate | clever-llvm | 0 | 1 | 31 |
| utf8-validate | simdutf8 (wasm) | 0 | 2 | 30 |
| utf8-validate | std::str::from_utf8 (wasm) | 25 | 1 | 6 |
| utf8-to-utf16le | clever-llvm | 0 | 2 | 30 |
| utf8-to-utf16le | node TextDecoder (native) | 13 | 2 | 17 |
| utf16le-to-utf8 | clever-llvm | 4 | 2 | 26 |
| utf16le-to-utf8 | node TextEncoder.encodeInto (native) | 25 | 2 | 5 |
| base64-encode | clever-llvm | 0 | 0 | 4 |
| base64-encode | base64-simd (wasm) | 0 | 0 | 4 |
| base64-encode | base64 (wasm) | 3 | 0 | 1 |
| base64-encode | node Buffer (native) | 0 | 0 | 4 |
| base64-decode | clever-llvm | 0 | 0 | 4 |
| base64-decode | base64-simd (wasm) | 0 | 0 | 4 |
| base64-decode | base64 (wasm) | 3 | 0 | 1 |
| base64-decode | node Buffer (native) | 1 | 0 | 3 |
| **all** | | **74** | **12** | **170** |

`clever wasm --direct` is slower than Clever's own LLVM route on almost every row; this is
an honest measure of the direct emitter today. Against the Rust crates built with
`+simd128`:

- **simdutf8:** loses on validation.
- **base64-simd:** loses on Base64.
- **`std::str::from_utf8` and the base64 crate:** wins.
- **Node's native built-ins:** wins UTF-16 → UTF-8 against `TextEncoder.encodeInto`
  (which includes reading a JS string) on most rows, and splits roughly even on UTF-8 →
  UTF-16 against `TextDecoder`.

## Native: every row

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 13.70 | 13.83 | 0.97x | 2/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 13.70 | 14.06 | 0.97x | 2/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 2.61 | 2.57 | 1.02x | 12/15 | tie |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 7.65 | 14.63 | 0.52x | 0/15 | loss |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 2.35 | 2.72 | 0.86x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 6.30 | 11.46 | 0.55x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 13.21 | 13.64 | 0.97x | 0/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 13.21 | 13.68 | 0.97x | 1/15 | loss |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 2.59 | 3.31 | 0.79x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 10.11 | 14.42 | 0.70x | 0/15 | loss |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 2.44 | 3.55 | 0.69x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 8.20 | 11.53 | 0.71x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 7.32 | 6.44 | 1.12x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 7.32 | 2.42 | 3.05x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 1.62 | 1.55 | 1.03x | 10/15 | tie |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 5.74 | 1.82 | 3.13x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 1.47 | 1.65 | 0.90x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 6.12 | 1.89 | 3.28x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 12.63 | 13.10 | 0.97x | 0/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 12.63 | 13.11 | 0.97x | 1/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 2.64 | 2.99 | 0.89x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 8.36 | 15.02 | 0.56x | 0/15 | loss |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 2.49 | 3.50 | 0.72x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 7.31 | 12.41 | 0.59x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 116.38 | 118.61 | 0.97x | 1/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 116.38 | 119.64 | 0.97x | 1/15 | loss |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 42.21 | 40.20 | 1.06x | 14/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 28.67 | 28.71 | 1.00x | 6/15 | tie |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 20.70 | 15.54 | 1.33x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 17.32 | 13.45 | 1.29x | 15/15 | **win** |

#### latin1-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 50.91 | 43.59 | 1.19x | 15/15 | **win** |

#### utf8-to-latin1: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 56.46 | 64.00 | 0.92x | 2/15 | loss |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 115.35 | 164.43 | 0.72x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 115.35 | 178.94 | 0.65x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 44.23 | 42.86 | 1.05x | 11/15 | tie |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 31.80 | 29.82 | 1.06x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 22.87 | 32.50 | 0.70x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 21.22 | 15.86 | 1.34x | 15/15 | **win** |

#### latin1-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 62.01 | 46.61 | 1.32x | 15/15 | **win** |

#### utf8-to-latin1: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 59.61 | 105.92 | 0.57x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 30.62 | 17.73 | 1.76x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 30.62 | 25.30 | 1.24x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 12.62 | 11.02 | 1.15x | 14/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 13.25 | 7.96 | 1.64x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 9.14 | 11.00 | 0.82x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 12.05 | 5.24 | 2.31x | 15/15 | **win** |

#### latin1-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 28.70 | 11.35 | 2.51x | 15/15 | **win** |

#### utf8-to-latin1: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 23.02 | 8.90 | 2.60x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 123.77 | 130.66 | 0.95x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 123.77 | 182.62 | 0.68x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 44.41 | 40.28 | 1.08x | 12/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 31.56 | 31.38 | 1.01x | 13/15 | tie |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 21.80 | 17.87 | 1.24x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 20.89 | 15.98 | 1.30x | 15/15 | **win** |

#### latin1-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 59.92 | 48.28 | 1.24x | 15/15 | **win** |

#### utf8-to-latin1: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 58.61 | 96.17 | 0.62x | 0/15 | loss |

#### base64-encode: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 16.22 | 32.52 | 0.50x | 0/15 | loss |

#### base64-encode: Clever vs base64-simd

| corpus | size | Clever GB/s | base64-simd GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 16.22 | 15.95 | 1.00x | 13/15 | tie |

#### base64-encode: Clever vs base64

| corpus | size | Clever GB/s | base64 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 16.22 | 6.30 | 2.57x | 15/15 | **win** |

#### base64-decode: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 12.04 | 18.23 | 0.66x | 0/15 | loss |

#### base64-decode: Clever vs base64-simd

| corpus | size | Clever GB/s | base64-simd GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 12.04 | 11.32 | 1.06x | 15/15 | **win** |

#### base64-decode: Clever vs base64

| corpus | size | Clever GB/s | base64 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 12.04 | 5.50 | 2.20x | 15/15 | **win** |

#### base64-encode: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 15.19 | 30.79 | 0.49x | 0/15 | loss |

#### base64-encode: Clever vs base64-simd

| corpus | size | Clever GB/s | base64-simd GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 15.19 | 15.21 | 1.00x | 7/15 | tie |

#### base64-encode: Clever vs base64

| corpus | size | Clever GB/s | base64 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 15.19 | 6.04 | 2.51x | 15/15 | **win** |

#### base64-decode: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 12.86 | 19.36 | 0.67x | 0/15 | loss |

#### base64-decode: Clever vs base64-simd

| corpus | size | Clever GB/s | base64-simd GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 12.86 | 12.18 | 1.06x | 15/15 | **win** |

#### base64-decode: Clever vs base64

| corpus | size | Clever GB/s | base64 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 12.86 | 5.99 | 2.15x | 15/15 | **win** |

#### base64-encode: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 4.48 | 16.08 | 0.28x | 0/15 | loss |

#### base64-encode: Clever vs base64-simd

| corpus | size | Clever GB/s | base64-simd GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 4.48 | 9.44 | 0.48x | 0/15 | loss |

#### base64-encode: Clever vs base64

| corpus | size | Clever GB/s | base64 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 4.48 | 4.87 | 0.92x | 0/15 | loss |

#### base64-decode: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 10.34 | 5.95 | 1.74x | 15/15 | **win** |

#### base64-decode: Clever vs base64-simd

| corpus | size | Clever GB/s | base64-simd GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 10.34 | 7.10 | 1.43x | 15/15 | **win** |

#### base64-decode: Clever vs base64

| corpus | size | Clever GB/s | base64 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 10.34 | 4.17 | 2.47x | 15/15 | **win** |

#### base64-encode: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 16.52 | 32.96 | 0.50x | 0/15 | loss |

#### base64-encode: Clever vs base64-simd

| corpus | size | Clever GB/s | base64-simd GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 16.52 | 16.39 | 1.00x | 12/15 | tie |

#### base64-encode: Clever vs base64

| corpus | size | Clever GB/s | base64 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 16.52 | 6.56 | 2.51x | 15/15 | **win** |

#### base64-decode: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 13.37 | 20.13 | 0.66x | 0/15 | loss |

#### base64-decode: Clever vs base64-simd

| corpus | size | Clever GB/s | base64-simd GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 13.37 | 12.57 | 1.06x | 15/15 | **win** |

#### base64-decode: Clever vs base64

| corpus | size | Clever GB/s | base64 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 13.37 | 6.26 | 2.14x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 14.30 | 14.75 | 0.97x | 0/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 14.30 | 14.76 | 0.97x | 0/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 7.10 | 5.75 | 1.23x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 16.60 | 14.72 | 1.13x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 6.40 | 7.98 | 0.80x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 12.85 | 12.92 | 0.99x | 6/15 | tie |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 14.28 | 14.68 | 0.97x | 0/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 14.28 | 14.72 | 0.97x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 7.16 | 5.66 | 1.27x | 14/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 17.20 | 13.92 | 1.25x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 6.10 | 7.64 | 0.80x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 14.09 | 12.43 | 1.13x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 8.49 | 7.38 | 1.14x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 8.49 | 2.26 | 3.72x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 5.94 | 2.25 | 2.66x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 6.94 | 3.04 | 2.15x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 5.54 | 2.41 | 2.29x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 6.41 | 2.77 | 2.32x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 14.19 | 14.64 | 0.97x | 0/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 14.19 | 14.59 | 0.97x | 1/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 7.30 | 5.78 | 1.26x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 17.35 | 14.79 | 1.17x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 6.53 | 8.10 | 0.80x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 13.82 | 13.27 | 1.04x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 14.23 | 14.68 | 0.97x | 0/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 14.23 | 14.64 | 0.98x | 0/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 2.80 | 2.76 | 1.02x | 13/15 | tie |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 8.59 | 16.24 | 0.53x | 0/15 | loss |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 2.63 | 3.02 | 0.86x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 7.09 | 12.76 | 0.56x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 14.17 | 14.59 | 0.97x | 1/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 14.17 | 14.69 | 0.97x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 2.78 | 3.61 | 0.77x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 9.77 | 15.26 | 0.64x | 0/15 | loss |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 2.61 | 3.81 | 0.68x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 8.56 | 12.10 | 0.71x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 8.41 | 7.46 | 1.12x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 8.41 | 3.10 | 2.71x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 2.74 | 1.95 | 1.41x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 7.05 | 2.41 | 2.91x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 2.64 | 2.30 | 1.14x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 6.67 | 2.16 | 3.03x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 14.35 | 14.73 | 0.97x | 0/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 14.35 | 14.74 | 0.97x | 0/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 2.81 | 3.21 | 0.88x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 9.06 | 16.23 | 0.56x | 0/15 | loss |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 2.63 | 3.61 | 0.73x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 7.64 | 12.83 | 0.60x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 14.31 | 14.69 | 0.97x | 0/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 14.31 | 14.69 | 0.97x | 0/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 1.32 | 1.18 | 1.12x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 0.63 | 1.85 | 0.34x | 0/15 | loss |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 1.01 | 2.44 | 0.41x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 1.08 | 1.78 | 0.61x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 14.00 | 14.55 | 0.96x | 1/15 | loss |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 14.00 | 14.54 | 0.96x | 2/15 | loss |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 1.35 | 2.66 | 0.50x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 0.77 | 3.37 | 0.23x | 0/15 | loss |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 1.08 | 3.53 | 0.31x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 1.67 | 3.30 | 0.51x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 8.45 | 7.54 | 1.12x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 8.45 | 2.72 | 3.06x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 1.59 | 2.21 | 0.72x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 1.22 | 3.01 | 0.41x | 0/15 | loss |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 1.21 | 2.63 | 0.46x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 2.07 | 2.40 | 0.88x | 2/15 | loss |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 14.34 | 14.71 | 0.97x | 0/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 14.34 | 14.73 | 0.97x | 0/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 1.42 | 2.38 | 0.59x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 0.68 | 3.44 | 0.20x | 0/15 | loss |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 1.07 | 3.06 | 0.35x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 1.40 | 2.63 | 0.54x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 14.34 | 14.70 | 0.98x | 0/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 14.34 | 14.71 | 0.97x | 0/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 2.73 | 2.72 | 1.01x | 8/15 | tie |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 8.26 | 15.28 | 0.54x | 0/15 | loss |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 2.62 | 3.00 | 0.88x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 7.04 | 12.59 | 0.56x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 14.28 | 14.65 | 0.97x | 0/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 14.28 | 14.71 | 0.97x | 2/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 2.80 | 3.61 | 0.77x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 10.12 | 15.42 | 0.65x | 0/15 | loss |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 2.63 | 3.77 | 0.70x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 8.56 | 12.38 | 0.69x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 8.37 | 7.46 | 1.11x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 8.37 | 2.94 | 2.85x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 2.78 | 1.94 | 1.42x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 6.77 | 2.42 | 2.81x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 2.61 | 2.27 | 1.15x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 6.55 | 2.51 | 2.62x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 14.12 | 14.28 | 0.98x | 5/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 14.12 | 14.45 | 0.97x | 3/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 2.78 | 3.22 | 0.86x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 8.76 | 15.18 | 0.57x | 0/15 | loss |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 2.63 | 3.58 | 0.73x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 7.66 | 12.85 | 0.60x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 14.23 | 14.69 | 0.97x | 0/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 14.23 | 14.61 | 0.97x | 1/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 2.94 | 2.28 | 1.28x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 5.40 | 4.13 | 1.33x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 2.99 | 2.12 | 1.42x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 4.76 | 2.76 | 1.73x | 15/15 | **win** |

#### latin1-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 10.71 | 9.93 | 1.09x | 9/15 | tie |

#### utf8-to-latin1: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 5.36 | 2.20 | 2.45x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 14.22 | 14.62 | 0.97x | 0/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 14.22 | 14.65 | 0.97x | 0/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 3.88 | 3.17 | 1.23x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 8.32 | 12.10 | 0.69x | 0/15 | loss |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 3.72 | 2.26 | 1.64x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 6.97 | 9.00 | 0.78x | 0/15 | loss |

#### latin1-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 11.81 | 14.26 | 0.83x | 0/15 | loss |

#### utf8-to-latin1: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 6.70 | 2.43 | 2.76x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 8.54 | 7.64 | 1.13x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 8.54 | 2.78 | 3.03x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 2.40 | 1.86 | 1.29x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 4.14 | 5.40 | 0.76x | 0/15 | loss |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 2.54 | 2.56 | 1.00x | 6/15 | tie |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 4.25 | 3.85 | 1.10x | 15/15 | **win** |

#### latin1-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 7.41 | 4.07 | 1.83x | 15/15 | **win** |

#### utf8-to-latin1: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 3.65 | 1.85 | 1.97x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 14.28 | 14.71 | 0.97x | 0/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 14.28 | 14.71 | 0.97x | 0/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 3.44 | 2.67 | 1.31x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 7.76 | 10.47 | 0.74x | 0/15 | loss |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 3.37 | 2.10 | 1.62x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 6.02 | 8.58 | 0.70x | 0/15 | loss |

#### latin1-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 10.70 | 12.53 | 0.85x | 0/15 | loss |

#### utf8-to-latin1: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 6.21 | 2.29 | 2.71x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 15.04 | 15.47 | 0.97x | 0/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 15.04 | 15.52 | 0.97x | 1/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 2.62 | 2.72 | 0.96x | 1/15 | loss |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 2.26 | 6.78 | 0.33x | 0/15 | loss |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 2.23 | 3.41 | 0.65x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 3.29 | 5.35 | 0.62x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 14.15 | 14.55 | 0.97x | 1/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 14.15 | 14.66 | 0.97x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 7.27 | 5.73 | 1.27x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 18.10 | 13.57 | 1.33x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 6.62 | 8.30 | 0.80x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 14.88 | 12.27 | 1.21x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 8.17 | 7.57 | 1.09x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 8.17 | 2.25 | 3.66x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 5.93 | 2.27 | 2.61x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 6.92 | 3.15 | 2.20x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 5.53 | 2.40 | 2.31x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 6.31 | 2.50 | 2.52x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 15.21 | 15.63 | 0.97x | 0/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 15.21 | 15.61 | 0.97x | 0/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 2.92 | 3.92 | 0.75x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 2.27 | 7.86 | 0.29x | 0/15 | loss |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 2.39 | 4.78 | 0.50x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 4.15 | 6.21 | 0.67x | 0/15 | loss |

## WebAssembly: every row

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 11.08 | 11.93 | 0.93x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 11.08 | 14.49 | 0.77x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 11.08 | 1.19 | 9.24x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 1.83 | 2.25 | 0.81x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 1.83 | 1.75 | 1.04x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 4.39 | 5.90 | 0.75x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 4.39 | 1.13 | 3.88x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 10.39 | 11.11 | 0.93x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 10.39 | 14.39 | 0.72x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 10.39 | 2.16 | 4.81x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 1.77 | 2.20 | 0.81x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 1.77 | 2.05 | 0.86x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 4.44 | 6.38 | 0.69x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 4.44 | 1.24 | 3.60x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 1.80 | 1.90 | 0.96x | 1/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 1.80 | 1.88 | 0.96x | 3/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 1.80 | 1.86 | 0.97x | 1/15 | loss |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 0.77 | 0.83 | 0.91x | 1/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 0.77 | 0.51 | 1.52x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 1.38 | 1.48 | 0.93x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 1.38 | 1.13 | 1.24x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 11.02 | 11.86 | 0.93x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 11.02 | 14.50 | 0.76x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 11.02 | 1.46 | 7.53x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 1.82 | 2.26 | 0.81x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 1.82 | 2.11 | 0.86x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 4.43 | 6.20 | 0.71x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 4.43 | 1.15 | 3.88x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 77.23 | 86.86 | 0.89x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 77.23 | 119.31 | 0.65x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 77.23 | 27.05 | 2.85x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 12.72 | 21.36 | 0.59x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 12.72 | 40.87 | 0.31x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 20.03 | 24.92 | 0.80x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 20.03 | 3.12 | 6.44x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 54.65 | 56.35 | 0.97x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 54.65 | 105.08 | 0.52x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 54.65 | 25.19 | 2.16x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 11.44 | 18.24 | 0.63x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 11.44 | 20.58 | 0.56x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 16.66 | 20.65 | 0.81x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 16.66 | 3.03 | 5.52x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 2.51 | 2.58 | 0.97x | 6/15 | tie |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 2.51 | 9.26 | 0.28x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 2.51 | 7.51 | 0.34x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 1.60 | 1.78 | 0.89x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 1.60 | 1.82 | 0.88x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 1.73 | 1.85 | 0.95x | 1/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 1.73 | 1.69 | 1.04x | 11/15 | tie |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 74.80 | 84.11 | 0.89x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 74.80 | 122.14 | 0.61x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 74.80 | 26.86 | 2.79x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 12.77 | 21.18 | 0.60x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 12.77 | 23.17 | 0.55x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 19.65 | 24.64 | 0.80x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 19.65 | 2.95 | 6.62x | 15/15 | **win** |

#### base64-encode: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 9.57 | 13.39 | 0.71x | 0/15 | loss |

#### base64-encode: Clever vs base64-simd (wasm)

| corpus | size | Clever GB/s | base64-simd (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 9.57 | 11.81 | 0.81x | 0/15 | loss |

#### base64-encode: Clever vs base64 (wasm)

| corpus | size | Clever GB/s | base64 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 9.57 | 4.11 | 2.28x | 15/15 | **win** |

#### base64-encode: Clever vs node Buffer (native)

| corpus | size | Clever GB/s | node Buffer (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 9.57 | 28.40 | 0.33x | 0/15 | loss |

#### base64-decode: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 6.55 | 11.36 | 0.56x | 0/15 | loss |

#### base64-decode: Clever vs base64-simd (wasm)

| corpus | size | Clever GB/s | base64-simd (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 6.55 | 8.70 | 0.75x | 0/15 | loss |

#### base64-decode: Clever vs base64 (wasm)

| corpus | size | Clever GB/s | base64 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 6.55 | 3.71 | 1.75x | 15/15 | **win** |

#### base64-decode: Clever vs node Buffer (native)

| corpus | size | Clever GB/s | node Buffer (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 6.55 | 16.15 | 0.40x | 0/15 | loss |

#### base64-encode: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 8.72 | 12.37 | 0.70x | 0/15 | loss |

#### base64-encode: Clever vs base64-simd (wasm)

| corpus | size | Clever GB/s | base64-simd (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 8.72 | 12.16 | 0.72x | 0/15 | loss |

#### base64-encode: Clever vs base64 (wasm)

| corpus | size | Clever GB/s | base64 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 8.72 | 4.22 | 2.07x | 15/15 | **win** |

#### base64-encode: Clever vs node Buffer (native)

| corpus | size | Clever GB/s | node Buffer (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 8.72 | 13.47 | 0.65x | 0/15 | loss |

#### base64-decode: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 6.18 | 10.89 | 0.57x | 0/15 | loss |

#### base64-decode: Clever vs base64-simd (wasm)

| corpus | size | Clever GB/s | base64-simd (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 6.18 | 8.98 | 0.69x | 0/15 | loss |

#### base64-decode: Clever vs base64 (wasm)

| corpus | size | Clever GB/s | base64 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 6.18 | 3.81 | 1.63x | 15/15 | **win** |

#### base64-decode: Clever vs node Buffer (native)

| corpus | size | Clever GB/s | node Buffer (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 6.18 | 8.65 | 0.71x | 0/15 | loss |

#### base64-encode: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 1.35 | 1.51 | 0.91x | 0/15 | loss |

#### base64-encode: Clever vs base64-simd (wasm)

| corpus | size | Clever GB/s | base64-simd (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 1.35 | 4.84 | 0.27x | 0/15 | loss |

#### base64-encode: Clever vs base64 (wasm)

| corpus | size | Clever GB/s | base64 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 1.35 | 2.89 | 0.46x | 0/15 | loss |

#### base64-encode: Clever vs node Buffer (native)

| corpus | size | Clever GB/s | node Buffer (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 1.35 | 1.66 | 0.81x | 0/15 | loss |

#### base64-decode: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 1.43 | 1.66 | 0.85x | 1/15 | loss |

#### base64-decode: Clever vs base64-simd (wasm)

| corpus | size | Clever GB/s | base64-simd (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 1.43 | 3.64 | 0.39x | 0/15 | loss |

#### base64-decode: Clever vs base64 (wasm)

| corpus | size | Clever GB/s | base64 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 1.43 | 2.68 | 0.53x | 0/15 | loss |

#### base64-decode: Clever vs node Buffer (native)

| corpus | size | Clever GB/s | node Buffer (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 1.43 | 1.07 | 1.34x | 15/15 | **win** |

#### base64-encode: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 9.61 | 13.72 | 0.70x | 0/15 | loss |

#### base64-encode: Clever vs base64-simd (wasm)

| corpus | size | Clever GB/s | base64-simd (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 9.61 | 12.20 | 0.79x | 0/15 | loss |

#### base64-encode: Clever vs base64 (wasm)

| corpus | size | Clever GB/s | base64 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 9.61 | 4.27 | 2.25x | 15/15 | **win** |

#### base64-encode: Clever vs node Buffer (native)

| corpus | size | Clever GB/s | node Buffer (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 9.61 | 14.63 | 0.66x | 0/15 | loss |

#### base64-decode: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 6.45 | 11.25 | 0.57x | 0/15 | loss |

#### base64-decode: Clever vs base64-simd (wasm)

| corpus | size | Clever GB/s | base64-simd (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 6.45 | 8.44 | 0.75x | 0/15 | loss |

#### base64-decode: Clever vs base64 (wasm)

| corpus | size | Clever GB/s | base64 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 6.45 | 3.75 | 1.74x | 15/15 | **win** |

#### base64-decode: Clever vs node Buffer (native)

| corpus | size | Clever GB/s | node Buffer (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 6.45 | 14.06 | 0.45x | 0/15 | loss |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 10.26 | 11.49 | 0.89x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 10.26 | 13.97 | 0.74x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 10.26 | 1.94 | 5.31x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 2.80 | 4.20 | 0.66x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 2.80 | 3.36 | 0.83x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 8.81 | 11.36 | 0.78x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 8.81 | 1.71 | 5.17x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 10.07 | 11.07 | 0.91x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 10.07 | 14.37 | 0.71x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 10.07 | 1.80 | 5.64x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 2.73 | 4.12 | 0.66x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 2.73 | 3.81 | 0.72x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 8.38 | 11.24 | 0.74x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 8.38 | 1.73 | 4.77x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 1.81 | 1.91 | 0.95x | 2/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 1.81 | 1.71 | 1.04x | 9/15 | tie |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 1.81 | 1.78 | 1.02x | 8/15 | tie |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 1.11 | 1.36 | 0.82x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 1.11 | 0.56 | 1.99x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 1.37 | 1.54 | 0.90x | 2/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 1.37 | 1.27 | 1.08x | 12/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 11.06 | 11.92 | 0.93x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 11.06 | 14.53 | 0.76x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 11.06 | 2.05 | 5.43x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 2.82 | 4.26 | 0.66x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 2.82 | 4.00 | 0.70x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 9.04 | 11.74 | 0.77x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 9.04 | 1.63 | 5.46x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 11.03 | 11.96 | 0.92x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 11.03 | 14.50 | 0.77x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 11.03 | 1.17 | 9.41x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 1.82 | 2.25 | 0.81x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 1.82 | 1.74 | 1.04x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 4.36 | 5.90 | 0.74x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 4.36 | 1.13 | 3.87x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 10.35 | 11.11 | 0.93x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 10.35 | 14.35 | 0.72x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 10.35 | 2.13 | 4.86x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 1.78 | 2.19 | 0.81x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 1.78 | 2.10 | 0.85x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 4.51 | 6.26 | 0.72x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 4.51 | 1.33 | 3.39x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 1.82 | 1.91 | 0.94x | 2/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 1.82 | 1.92 | 0.95x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 1.82 | 1.94 | 0.94x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 0.92 | 1.06 | 0.86x | 1/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 0.92 | 0.50 | 1.84x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 1.41 | 1.52 | 0.92x | 2/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 1.41 | 1.13 | 1.23x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 11.00 | 11.88 | 0.92x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 11.00 | 14.51 | 0.76x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 11.00 | 1.49 | 7.37x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 1.81 | 2.26 | 0.80x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 1.81 | 2.10 | 0.86x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 4.37 | 6.20 | 0.71x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 4.37 | 1.14 | 3.78x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 8.81 | 10.80 | 0.88x | 1/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 8.81 | 12.03 | 0.74x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 8.81 | 1.26 | 7.47x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 0.60 | 0.64 | 0.94x | 2/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 0.60 | 0.60 | 0.97x | 6/15 | tie |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 0.40 | 0.43 | 0.91x | 4/15 | tie |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 0.40 | 0.66 | 0.59x | 0/15 | loss |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 5.78 | 6.20 | 0.92x | 2/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 5.78 | 8.20 | 0.71x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 5.78 | 1.64 | 3.67x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 0.95 | 0.96 | 0.99x | 6/15 | tie |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 0.95 | 1.50 | 0.62x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 0.82 | 0.62 | 1.31x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 0.82 | 1.13 | 0.73x | 0/15 | loss |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 1.76 | 1.81 | 0.96x | 2/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 1.76 | 2.01 | 0.87x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 1.76 | 1.98 | 0.87x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 0.73 | 0.79 | 0.94x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 0.73 | 0.50 | 1.46x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 0.70 | 0.68 | 1.03x | 12/15 | **win** |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 0.70 | 0.95 | 0.74x | 0/15 | loss |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 10.40 | 11.55 | 0.90x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 10.40 | 13.95 | 0.75x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 10.40 | 1.85 | 5.52x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 1.10 | 1.18 | 0.93x | 2/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 1.10 | 1.92 | 0.57x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 0.71 | 0.60 | 1.19x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 0.71 | 1.03 | 0.70x | 0/15 | loss |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 10.44 | 11.82 | 0.90x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 10.44 | 14.38 | 0.75x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 10.44 | 1.17 | 9.08x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 1.76 | 2.14 | 0.83x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 1.76 | 1.68 | 1.04x | 14/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 4.41 | 5.89 | 0.75x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 4.41 | 1.15 | 3.82x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 10.02 | 10.79 | 0.92x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 10.02 | 14.15 | 0.72x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 10.02 | 2.08 | 4.86x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 1.78 | 2.17 | 0.81x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 1.78 | 2.09 | 0.85x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 4.42 | 6.16 | 0.72x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 4.42 | 1.32 | 3.37x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 1.84 | 1.97 | 0.94x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 1.84 | 1.91 | 0.95x | 1/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 1.84 | 1.94 | 0.95x | 1/15 | loss |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 0.89 | 1.08 | 0.85x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 0.89 | 0.50 | 1.81x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 1.36 | 1.47 | 0.92x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 1.36 | 1.14 | 1.18x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 10.93 | 11.78 | 0.93x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 10.93 | 14.41 | 0.76x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 10.93 | 1.46 | 7.49x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 1.81 | 2.25 | 0.81x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 1.81 | 2.14 | 0.84x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 4.30 | 6.24 | 0.69x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 4.30 | 1.16 | 3.72x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 10.95 | 11.88 | 0.92x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 10.95 | 14.35 | 0.77x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 10.95 | 1.22 | 8.98x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 1.85 | 2.31 | 0.80x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 1.85 | 1.42 | 1.30x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 2.71 | 3.40 | 0.80x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 2.71 | 1.58 | 1.71x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 10.53 | 11.32 | 0.93x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 10.53 | 14.46 | 0.73x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 10.53 | 3.71 | 2.84x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 2.30 | 3.05 | 0.76x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 2.30 | 1.77 | 1.31x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 3.62 | 4.86 | 0.74x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 3.62 | 3.05 | 1.19x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 1.81 | 1.90 | 0.95x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 1.81 | 2.44 | 0.73x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 1.81 | 2.47 | 0.72x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 0.85 | 0.88 | 0.99x | 3/15 | tie |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 0.85 | 0.47 | 1.80x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 1.07 | 1.22 | 0.87x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 1.07 | 1.67 | 0.64x | 0/15 | loss |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 10.97 | 11.88 | 0.93x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 10.97 | 14.40 | 0.76x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 10.97 | 3.30 | 3.34x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 2.06 | 2.89 | 0.71x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 2.06 | 1.70 | 1.21x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 3.13 | 4.36 | 0.72x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 3.13 | 2.23 | 1.43x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 11.62 | 12.52 | 0.93x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 11.62 | 15.22 | 0.76x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 11.62 | 1.49 | 7.75x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 1.75 | 2.09 | 0.84x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 1.75 | 1.75 | 1.00x | 7/15 | tie |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 1.97 | 1.93 | 1.02x | 15/15 | tie |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 1.97 | 1.15 | 1.71x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 10.37 | 11.09 | 0.94x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 10.37 | 14.36 | 0.72x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 10.37 | 1.76 | 5.87x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 2.69 | 4.24 | 0.63x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 2.69 | 3.88 | 0.70x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 8.45 | 10.82 | 0.78x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 8.45 | 1.56 | 5.40x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 1.82 | 1.93 | 0.94x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 1.82 | 1.75 | 1.03x | 11/15 | tie |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 1.82 | 1.72 | 1.05x | 12/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 1.08 | 1.33 | 0.82x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 1.08 | 0.55 | 1.93x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 1.31 | 1.49 | 0.87x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 1.31 | 1.25 | 1.03x | 11/15 | tie |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 11.73 | 12.56 | 0.94x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 11.73 | 15.46 | 0.76x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 11.73 | 2.07 | 5.68x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 1.94 | 2.32 | 0.84x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 1.94 | 2.62 | 0.74x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 2.11 | 1.89 | 1.13x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 2.11 | 1.29 | 1.64x | 15/15 | **win** |
