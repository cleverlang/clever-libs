# Benchmarks

Apple M5 Max (macOS, arm64), 2026-11-24. Every win, tie and loss is listed; nothing is left
out. The raw per-round times are in `bench/results/`. To reproduce: `bench/run.sh 15 20`
(native), `bench/wasm/run.sh 15 20` (Wasm), then `bench/write_md.py`.

## Method

- **Native.** `out/dist/clever_utf8.c` is compiled with `clang -O3 -mcpu=native` (Apple clang
  21). simdutf 9.4.0 is built **from its source release with the same clang and flags**,
  and its active kernel is `arm64`. The Rust crates (simdutf8 0.1.5, base64-simd 0.8.0,
  base64 0.22.1) are built in release mode with fat LTO and `-C target-cpu=native`;
  simdutf8 and base64-simd take their NEON paths. All of them run in one C++ harness
  (`bench/c/bench.cpp`). Every output is checked against Clever's before timing.
- **Rounds.** There are 15 paired rounds of about 20 ms per implementation and
  workload, in an order shuffled each round. The speedup is the median over rounds of
  (baseline ns / Clever ns) measured in the same round; above 1, Clever is faster.
  - **W** (win): speedup ≥ 1.03 and Clever faster in at least 80% of the rounds.
  - **L** (loss): speedup ≤ 0.97 and Clever slower in at least 80% of the rounds.
  - **=** (tie): anything else.
- **GB/s.** Bytes of the workload's text in UTF-8 per second. UTF-16 and UTF-32 inputs are
  the same text, so every row of a corpus has one denominator. Base64 rows use the size of
  the Base64 text.
- **Corpora** (`bench/corpus.py`): synthetic, deterministic, word-structured text per
  script, cut at a character boundary to at most 64 B, 4 KiB, 64 KiB or 1 MiB. Base64
  inputs are random bytes, encoded with the standard padded alphabet. URL-safe Base64 is
  tested but not benchmarked.
- **What each call does.**
  - Every transcoder validates. Clever also checks the output capacity; simdutf's
    `convert_*` functions trust the caller's buffer.
  - Base64 decoding is strict on every side: Clever; simdutf's `base64_to_binary_safe`
    with `last_chunk_handling_options::strict`; base64-simd `STANDARD`; base64
    `STANDARD`.
- **Wasm.** Run under Node v24.14.1 with `node --no-maglev`.
  - The reference column is `out/dist/clever_utf8.wasm` (`clever wasm --direct`, SIMD128).
  - `clever-llvm` is Clever's LLVM route (`clever wasm`, `-msimd128`).
  - The Rust crates are built for `wasm32-unknown-unknown` with `+simd128`.
  - simdutf has no Wasm SIMD kernel and is not in the Wasm tables.
  - The `node … (native)` columns are Node's built-ins: native C++, **not Wasm**,
    including the cost of making a JS string or Buffer. They are context.

## Native: tally

| workload | vs | win | tie | loss |
|---|---|---|---|---|
| utf8-validate | simdutf | 10 | 22 | 0 |
| utf8-validate | simdutf8 | 8 | 24 | 0 |
| utf8-to-utf16le | simdutf | 30 | 1 | 1 |
| utf16le-to-utf8 | simdutf | 23 | 3 | 6 |
| utf8-to-utf32 | simdutf | 24 | 5 | 3 |
| utf32-to-utf8 | simdutf | 31 | 1 | 0 |
| latin1-to-utf8 | simdutf | 6 | 0 | 2 |
| utf8-to-latin1 | simdutf | 6 | 2 | 0 |
| base64-encode | simdutf | 0 | 1 | 3 |
| base64-encode | base64-simd | 4 | 0 | 0 |
| base64-encode | base64 | 4 | 0 | 0 |
| base64-decode | simdutf | 1 | 0 | 3 |
| base64-decode | base64-simd | 4 | 0 | 0 |
| base64-decode | base64 | 4 | 0 | 0 |
| **all** | | **155** | **59** | **18** |

### Against simdutf

- At 64 B Clever wins 41 of 46 rows against simdutf.
- utf8-validate at 64 KiB and 1 MiB: 1 wins, 15 ties, 0 losses; speedups 0.98–1.39x (Clever faster in a median of 3 of 15 rounds).
- utf8-to-utf16le at 64 KiB and 1 MiB: 15 wins, 1 ties, 0 losses; speedups 0.98–2.36x (Clever faster in a median of 15 of 15 rounds).
- utf16le-to-utf8 at 64 KiB and 1 MiB: 12 wins, 2 ties, 2 losses; speedups 0.77–2.30x (Clever faster in a median of 15 of 15 rounds).
- utf8-to-utf32 at 64 KiB and 1 MiB: 12 wins, 3 ties, 1 losses; speedups 0.86–2.57x (Clever faster in a median of 15 of 15 rounds).
- utf32-to-utf8 at 64 KiB and 1 MiB: 15 wins, 1 ties, 0 losses; speedups 0.99–2.85x (Clever faster in a median of 15 of 15 rounds).
- latin1-to-utf8 at 64 KiB and 1 MiB: 3 wins, 0 ties, 1 losses; speedups 0.91–1.64x (Clever faster in a median of 13 of 15 rounds).
- utf8-to-latin1 at 64 KiB and 1 MiB: 2 wins, 2 ties, 0 losses; speedups 0.96–2.86x (Clever faster in a median of 10 of 15 rounds).
- base64-encode at 64 KiB and 1 MiB: 0 wins, 0 ties, 2 losses; speedups 0.76–0.77x (Clever faster in a median of 0 of 15 rounds).
- base64-decode at 64 KiB and 1 MiB: 0 wins, 0 ties, 2 losses; speedups 0.81–0.84x (Clever faster in a median of 0 of 15 rounds).

| workload | corpus | 64 B | 4 KiB | 64 KiB | 1 MiB |
|---|---|---:|---:|---:|---:|
| utf8-validate | arabic | 1.10x W | 0.99x = | 0.99x = | 0.99x = |
| utf8-validate | ascii | 1.55x W | 1.07x W | 1.39x W | 1.02x = |
| utf8-validate | cjk | 1.06x W | 0.98x = | 0.99x = | 0.99x = |
| utf8-validate | cyrillic | 1.12x W | 0.99x = | 0.99x = | 0.99x = |
| utf8-validate | emoji | 1.14x W | 0.98x = | 0.98x = | 0.99x = |
| utf8-validate | greek | 1.10x W | 0.98x = | 0.99x = | 0.98x = |
| utf8-validate | latin | 1.14x W | 0.99x = | 0.99x = | 0.99x = |
| utf8-validate | mixed | 1.13x W | 0.98x = | 0.99x = | 0.98x = |
| utf8-to-utf16le | arabic | 1.07x W | 1.38x W | 1.57x W | 1.82x W |
| utf8-to-utf16le | ascii | 1.11x W | 1.04x W | 1.21x W | 1.03x W |
| utf8-to-utf16le | cjk | 2.95x W | 1.92x W | 1.90x W | 1.75x W |
| utf8-to-utf16le | cyrillic | 2.62x W | 1.38x W | 1.57x W | 1.86x W |
| utf8-to-utf16le | emoji | 1.21x W | 0.91x L | 0.98x = | 2.13x W |
| utf8-to-utf16le | greek | 2.80x W | 1.45x W | 1.64x W | 1.88x W |
| utf8-to-utf16le | latin | 1.57x W | 2.24x W | 2.36x W | 1.96x W |
| utf8-to-utf16le | mixed | 2.85x W | 1.89x W | 1.32x W | 1.83x W |
| utf16le-to-utf8 | arabic | 3.48x W | 1.06x W | 1.04x W | 1.05x W |
| utf16le-to-utf8 | ascii | 1.40x W | 1.39x W | 0.94x = | 1.17x W |
| utf16le-to-utf8 | cjk | 1.98x W | 1.31x W | 1.17x W | 1.07x W |
| utf16le-to-utf8 | cyrillic | 3.35x W | 1.05x W | 1.05x W | 1.04x W |
| utf16le-to-utf8 | emoji | 0.89x L | 0.74x L | 0.77x L | 1.43x W |
| utf16le-to-utf8 | greek | 3.28x W | 1.01x = | 1.03x W | 1.08x W |
| utf16le-to-utf8 | latin | 0.94x L | 0.85x L | 1.01x = | 2.30x W |
| utf16le-to-utf8 | mixed | 2.05x W | 1.28x W | 0.87x L | 1.06x W |
| utf8-to-utf32 | arabic | 0.97x = | 1.20x W | 1.25x W | 1.53x W |
| utf8-to-utf32 | ascii | 0.86x L | 0.98x = | 1.00x = | 1.00x = |
| utf8-to-utf32 | cjk | 2.53x W | 1.29x W | 1.26x W | 1.24x W |
| utf8-to-utf32 | cyrillic | 1.98x W | 1.16x W | 1.26x W | 1.54x W |
| utf8-to-utf32 | emoji | 1.06x W | 0.73x L | 0.86x L | 1.03x W |
| utf8-to-utf32 | greek | 2.05x W | 1.26x W | 1.27x W | 1.56x W |
| utf8-to-utf32 | latin | 1.11x W | 2.69x W | 2.57x W | 1.94x W |
| utf8-to-utf32 | mixed | 2.60x W | 1.23x W | 1.02x = | 1.29x W |
| utf32-to-utf8 | arabic | 3.77x W | 1.24x W | 1.23x W | 1.24x W |
| utf32-to-utf8 | ascii | 2.08x W | 1.26x W | 1.22x W | 1.20x W |
| utf32-to-utf8 | cjk | 2.33x W | 1.16x W | 1.06x W | 0.99x = |
| utf32-to-utf8 | cyrillic | 3.71x W | 1.22x W | 1.23x W | 1.22x W |
| utf32-to-utf8 | emoji | 1.31x W | 1.21x W | 1.48x W | 2.22x W |
| utf32-to-utf8 | greek | 3.22x W | 1.19x W | 1.20x W | 1.21x W |
| utf32-to-utf8 | latin | 1.39x W | 1.23x W | 1.25x W | 2.85x W |
| utf32-to-utf8 | mixed | 2.59x W | 1.17x W | 1.30x W | 1.62x W |
| latin1-to-utf8 | ascii | 1.18x W | 2.40x W | 1.64x W | 1.23x W |
| latin1-to-utf8 | latin | 1.96x W | 0.84x L | 0.91x L | 1.06x W |
| utf8-to-latin1 | ascii | 1.54x W | 1.08x W | 0.96x = | 0.98x = |
| utf8-to-latin1 | latin | 1.91x W | 2.89x W | 2.86x W | 2.81x W |
| base64-encode | b64 | 0.99x = | 0.75x L | 0.77x L | 0.76x L |
| base64-decode | b64 | 1.85x W | 0.83x L | 0.84x L | 0.81x L |

### Against simdutf8

- At 64 B Clever wins 8 of 8 rows against simdutf8.
- utf8-validate at 64 KiB and 1 MiB: 0 wins, 16 ties, 0 losses; speedups 0.98–1.01x (Clever faster in a median of 3 of 15 rounds).

| workload | corpus | 64 B | 4 KiB | 64 KiB | 1 MiB |
|---|---|---:|---:|---:|---:|
| utf8-validate | arabic | 3.10x W | 0.98x = | 0.99x = | 1.00x = |
| utf8-validate | ascii | 1.18x W | 0.98x = | 1.00x = | 1.01x = |
| utf8-validate | cjk | 3.63x W | 0.98x = | 0.98x = | 0.98x = |
| utf8-validate | cyrillic | 3.01x W | 0.99x = | 0.99x = | 0.99x = |
| utf8-validate | emoji | 2.80x W | 0.98x = | 0.98x = | 0.99x = |
| utf8-validate | greek | 3.27x W | 0.98x = | 0.98x = | 0.99x = |
| utf8-validate | latin | 3.13x W | 0.99x = | 0.99x = | 0.99x = |
| utf8-validate | mixed | 3.69x W | 0.98x = | 0.99x = | 0.98x = |

### Against base64-simd

- At 64 B Clever wins 2 of 2 rows against base64-simd.
- base64-encode at 64 KiB and 1 MiB: 2 wins, 0 ties, 0 losses; speedups 1.50–1.52x (Clever faster in a median of 15 of 15 rounds).
- base64-decode at 64 KiB and 1 MiB: 2 wins, 0 ties, 0 losses; speedups 1.29–1.31x (Clever faster in a median of 15 of 15 rounds).

| workload | corpus | 64 B | 4 KiB | 64 KiB | 1 MiB |
|---|---|---:|---:|---:|---:|
| base64-encode | b64 | 1.70x W | 1.50x W | 1.52x W | 1.50x W |
| base64-decode | b64 | 1.62x W | 1.32x W | 1.29x W | 1.31x W |

### Against base64

- At 64 B Clever wins 2 of 2 rows against base64.
- base64-encode at 64 KiB and 1 MiB: 2 wins, 0 ties, 0 losses; speedups 3.71–3.72x (Clever faster in a median of 15 of 15 rounds).
- base64-decode at 64 KiB and 1 MiB: 2 wins, 0 ties, 0 losses; speedups 2.59–2.68x (Clever faster in a median of 15 of 15 rounds).

| workload | corpus | 64 B | 4 KiB | 64 KiB | 1 MiB |
|---|---|---:|---:|---:|---:|
| base64-encode | b64 | 3.30x W | 3.70x W | 3.72x W | 3.71x W |
| base64-decode | b64 | 2.68x W | 2.62x W | 2.59x W | 2.68x W |

## WebAssembly: tally

Against the Wasm baselines only (simdutf8 (wasm), std::str::from_utf8 (wasm), base64-simd (wasm), base64 (wasm)): **36 wins, 0 ties, 44 losses**. The tally below also counts Clever's LLVM route and Node's native built-ins.

| workload | vs | win | tie | loss |
|---|---|---|---|---|
| utf8-validate | clever-llvm | 0 | 1 | 31 |
| utf8-validate | simdutf8 (wasm) | 0 | 0 | 32 |
| utf8-validate | std::str::from_utf8 (wasm) | 24 | 0 | 8 |
| utf8-to-utf16le | clever-llvm | 1 | 0 | 31 |
| utf8-to-utf16le | node TextDecoder (native) | 26 | 0 | 6 |
| utf16le-to-utf8 | clever-llvm | 0 | 0 | 32 |
| utf16le-to-utf8 | node TextEncoder.encodeInto (native) | 30 | 0 | 2 |
| base64-encode | clever-llvm | 0 | 2 | 2 |
| base64-encode | base64-simd (wasm) | 3 | 0 | 1 |
| base64-encode | base64 (wasm) | 3 | 0 | 1 |
| base64-encode | node Buffer (native) | 2 | 1 | 1 |
| base64-decode | clever-llvm | 0 | 2 | 2 |
| base64-decode | base64-simd (wasm) | 3 | 0 | 1 |
| base64-decode | base64 (wasm) | 3 | 0 | 1 |
| base64-decode | node Buffer (native) | 2 | 1 | 1 |
| **all** | | **97** | **7** | **152** |

### Against clever-llvm

- At 64 B Clever wins 1 of 26 rows against clever-llvm.
- utf8-validate at 64 KiB and 1 MiB: 0 wins, 0 ties, 16 losses; speedups 0.81–0.90x (Clever faster in a median of 0 of 15 rounds).
- utf8-to-utf16le at 64 KiB and 1 MiB: 0 wins, 0 ties, 16 losses; speedups 0.58–0.87x (Clever faster in a median of 0 of 15 rounds).
- utf16le-to-utf8 at 64 KiB and 1 MiB: 0 wins, 0 ties, 16 losses; speedups 0.68–0.86x (Clever faster in a median of 0 of 15 rounds).
- base64-encode at 64 KiB and 1 MiB: 0 wins, 1 ties, 1 losses; speedups 0.95–0.96x (Clever faster in a median of 3 of 15 rounds).
- base64-decode at 64 KiB and 1 MiB: 0 wins, 2 ties, 0 losses; speedups 0.99–1.02x (Clever faster in a median of 10 of 15 rounds).

| workload | corpus | 64 B | 4 KiB | 64 KiB | 1 MiB |
|---|---|---:|---:|---:|---:|
| utf8-validate | arabic | 0.92x L | 0.89x L | 0.87x L | 0.89x L |
| utf8-validate | ascii | 0.98x = | 0.86x L | 0.81x L | 0.84x L |
| utf8-validate | cjk | 0.91x L | 0.90x L | 0.90x L | 0.87x L |
| utf8-validate | cyrillic | 0.91x L | 0.90x L | 0.88x L | 0.90x L |
| utf8-validate | emoji | 0.92x L | 0.90x L | 0.88x L | 0.89x L |
| utf8-validate | greek | 0.91x L | 0.90x L | 0.88x L | 0.88x L |
| utf8-validate | latin | 0.92x L | 0.91x L | 0.90x L | 0.89x L |
| utf8-validate | mixed | 0.92x L | 0.90x L | 0.89x L | 0.88x L |
| utf8-to-utf16le | arabic | 0.96x L | 0.81x L | 0.80x L | 0.66x L |
| utf8-to-utf16le | ascii | 0.88x L | 0.62x L | 0.58x L | 0.58x L |
| utf8-to-utf16le | cjk | 0.85x L | 0.74x L | 0.74x L | 0.75x L |
| utf8-to-utf16le | cyrillic | 0.86x L | 0.80x L | 0.80x L | 0.66x L |
| utf8-to-utf16le | emoji | 0.86x L | 0.82x L | 0.81x L | 0.87x L |
| utf8-to-utf16le | greek | 0.88x L | 0.82x L | 0.81x L | 0.65x L |
| utf8-to-utf16le | latin | 1.04x W | 0.75x L | 0.77x L | 0.80x L |
| utf8-to-utf16le | mixed | 0.85x L | 0.75x L | 0.79x L | 0.73x L |
| utf16le-to-utf8 | arabic | 0.94x L | 0.71x L | 0.70x L | 0.70x L |
| utf16le-to-utf8 | ascii | 0.95x L | 0.78x L | 0.76x L | 0.81x L |
| utf16le-to-utf8 | cjk | 0.85x L | 0.77x L | 0.80x L | 0.80x L |
| utf16le-to-utf8 | cyrillic | 0.93x L | 0.71x L | 0.70x L | 0.71x L |
| utf16le-to-utf8 | emoji | 0.86x L | 0.81x L | 0.81x L | 0.86x L |
| utf16le-to-utf8 | greek | 0.90x L | 0.70x L | 0.70x L | 0.71x L |
| utf16le-to-utf8 | latin | 0.88x L | 0.70x L | 0.68x L | 0.83x L |
| utf16le-to-utf8 | mixed | 0.85x L | 0.79x L | 0.79x L | 0.78x L |
| base64-encode | b64 | 0.95x L | 0.97x = | 0.96x L | 0.95x = |
| base64-decode | b64 | 0.94x L | 0.96x L | 0.99x = | 1.02x = |

### Against simdutf8 (wasm)

- At 64 B Clever wins 0 of 8 rows against simdutf8 (wasm).
- utf8-validate at 64 KiB and 1 MiB: 0 wins, 0 ties, 16 losses; speedups 0.74–0.92x (Clever faster in a median of 0 of 15 rounds).

| workload | corpus | 64 B | 4 KiB | 64 KiB | 1 MiB |
|---|---|---:|---:|---:|---:|
| utf8-validate | arabic | 0.97x L | 0.72x L | 0.75x L | 0.77x L |
| utf8-validate | ascii | 0.29x L | 0.63x L | 0.87x L | 0.92x L |
| utf8-validate | cjk | 0.90x L | 0.73x L | 0.77x L | 0.75x L |
| utf8-validate | cyrillic | 0.93x L | 0.73x L | 0.75x L | 0.77x L |
| utf8-validate | emoji | 0.86x L | 0.72x L | 0.74x L | 0.76x L |
| utf8-validate | greek | 0.95x L | 0.72x L | 0.76x L | 0.74x L |
| utf8-validate | latin | 0.72x L | 0.73x L | 0.76x L | 0.76x L |
| utf8-validate | mixed | 0.86x L | 0.73x L | 0.76x L | 0.76x L |

### Against std::str::from_utf8 (wasm)

- At 64 B Clever wins 0 of 8 rows against std::str::from_utf8 (wasm).
- utf8-validate at 64 KiB and 1 MiB: 16 wins, 0 ties, 0 losses; speedups 3.63–9.40x (Clever faster in a median of 15 of 15 rounds).

| workload | corpus | 64 B | 4 KiB | 64 KiB | 1 MiB |
|---|---|---:|---:|---:|---:|
| utf8-validate | arabic | 0.95x L | 4.80x W | 7.34x W | 9.17x W |
| utf8-validate | ascii | 0.36x L | 2.62x W | 3.87x W | 4.05x W |
| utf8-validate | cjk | 0.89x L | 5.37x W | 5.59x W | 5.35x W |
| utf8-validate | cyrillic | 0.92x L | 4.83x W | 7.37x W | 9.40x W |
| utf8-validate | emoji | 0.87x L | 4.23x W | 5.62x W | 7.92x W |
| utf8-validate | greek | 0.94x L | 4.92x W | 7.65x W | 9.27x W |
| utf8-validate | latin | 0.69x L | 3.06x W | 3.63x W | 8.75x W |
| utf8-validate | mixed | 0.85x L | 5.29x W | 5.15x W | 7.61x W |

### Against node TextDecoder (native)

- At 64 B Clever wins 7 of 8 rows against node TextDecoder (native).
- utf8-to-utf16le at 64 KiB and 1 MiB: 13 wins, 0 ties, 3 losses; speedups 0.38–1.95x (Clever faster in a median of 15 of 15 rounds).

| workload | corpus | 64 B | 4 KiB | 64 KiB | 1 MiB |
|---|---|---:|---:|---:|---:|
| utf8-to-utf16le | arabic | 1.67x W | 1.42x W | 1.44x W | 1.44x W |
| utf8-to-utf16le | ascii | 0.89x L | 0.69x L | 0.68x L | 0.38x L |
| utf8-to-utf16le | cjk | 2.17x W | 1.30x W | 1.32x W | 1.51x W |
| utf8-to-utf16le | cyrillic | 2.22x W | 1.42x W | 1.40x W | 1.45x W |
| utf8-to-utf16le | emoji | 1.60x W | 0.88x L | 0.91x L | 1.49x W |
| utf8-to-utf16le | greek | 2.22x W | 1.44x W | 1.44x W | 1.44x W |
| utf8-to-utf16le | latin | 2.01x W | 1.87x W | 1.95x W | 1.77x W |
| utf8-to-utf16le | mixed | 2.12x W | 1.30x W | 1.15x W | 1.55x W |

### Against node TextEncoder.encodeInto (native)

- At 64 B Clever wins 6 of 8 rows against node TextEncoder.encodeInto (native).
- utf16le-to-utf8 at 64 KiB and 1 MiB: 16 wins, 0 ties, 0 losses; speedups 1.54–8.00x (Clever faster in a median of 15 of 15 rounds).

| workload | corpus | 64 B | 4 KiB | 64 KiB | 1 MiB |
|---|---|---:|---:|---:|---:|
| utf16le-to-utf8 | arabic | 1.29x W | 6.38x W | 7.74x W | 7.85x W |
| utf16le-to-utf8 | ascii | 1.10x W | 6.65x W | 7.72x W | 7.87x W |
| utf16le-to-utf8 | cjk | 1.16x W | 5.29x W | 5.61x W | 5.60x W |
| utf16le-to-utf8 | cyrillic | 1.31x W | 6.11x W | 7.78x W | 7.96x W |
| utf16le-to-utf8 | emoji | 0.87x L | 1.55x W | 1.77x W | 1.54x W |
| utf16le-to-utf8 | greek | 1.28x W | 5.87x W | 7.67x W | 8.00x W |
| utf16le-to-utf8 | latin | 0.77x L | 1.92x W | 2.40x W | 2.98x W |
| utf16le-to-utf8 | mixed | 1.06x W | 5.16x W | 3.37x W | 3.85x W |

### Against base64-simd (wasm)

- At 64 B Clever wins 0 of 2 rows against base64-simd (wasm).
- base64-encode at 64 KiB and 1 MiB: 2 wins, 0 ties, 0 losses; speedups 1.52–1.52x (Clever faster in a median of 15 of 15 rounds).
- base64-decode at 64 KiB and 1 MiB: 2 wins, 0 ties, 0 losses; speedups 1.68–1.74x (Clever faster in a median of 15 of 15 rounds).

| workload | corpus | 64 B | 4 KiB | 64 KiB | 1 MiB |
|---|---|---:|---:|---:|---:|
| base64-encode | b64 | 0.33x L | 1.35x W | 1.52x W | 1.52x W |
| base64-decode | b64 | 0.44x L | 1.46x W | 1.68x W | 1.74x W |

### Against base64 (wasm)

- At 64 B Clever wins 0 of 2 rows against base64 (wasm).
- base64-encode at 64 KiB and 1 MiB: 2 wins, 0 ties, 0 losses; speedups 4.29–4.33x (Clever faster in a median of 15 of 15 rounds).
- base64-decode at 64 KiB and 1 MiB: 2 wins, 0 ties, 0 losses; speedups 3.98–4.09x (Clever faster in a median of 15 of 15 rounds).

| workload | corpus | 64 B | 4 KiB | 64 KiB | 1 MiB |
|---|---|---:|---:|---:|---:|
| base64-encode | b64 | 0.57x L | 4.00x W | 4.29x W | 4.33x W |
| base64-decode | b64 | 0.59x L | 3.35x W | 3.98x W | 4.09x W |

### Against node Buffer (native)

- At 64 B Clever wins 1 of 2 rows against node Buffer (native).
- base64-encode at 64 KiB and 1 MiB: 1 wins, 0 ties, 1 losses; speedups 0.63–1.24x (Clever faster in a median of 7 of 15 rounds).
- base64-decode at 64 KiB and 1 MiB: 0 wins, 1 ties, 1 losses; speedups 0.94–1.00x (Clever faster in a median of 4 of 15 rounds).

| workload | corpus | 64 B | 4 KiB | 64 KiB | 1 MiB |
|---|---|---:|---:|---:|---:|
| base64-encode | b64 | 0.98x = | 1.20x W | 1.24x W | 0.63x L |
| base64-decode | b64 | 1.50x W | 1.42x W | 1.00x = | 0.94x L |

## Native: every row

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 14.01 | 14.39 | 0.99x | 5/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 14.01 | 14.00 | 1.00x | 8/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 4.87 | 2.67 | 1.82x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 16.11 | 15.17 | 1.05x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 4.45 | 2.90 | 1.53x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 14.38 | 11.88 | 1.24x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 14.01 | 14.05 | 0.99x | 4/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 14.01 | 14.11 | 0.98x | 5/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 4.81 | 3.46 | 1.38x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 15.52 | 14.63 | 1.06x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 4.39 | 3.68 | 1.20x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 14.65 | 11.65 | 1.24x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 8.27 | 7.60 | 1.10x | 14/15 | **win** |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 8.27 | 2.62 | 3.10x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 2.16 | 2.03 | 1.07x | 13/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 8.44 | 2.43 | 3.48x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 2.09 | 2.14 | 0.97x | 4/15 | tie |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 8.59 | 2.23 | 3.77x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 13.59 | 14.02 | 0.99x | 5/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 13.59 | 13.83 | 0.99x | 4/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 4.75 | 3.05 | 1.57x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 15.42 | 14.59 | 1.04x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 4.23 | 3.38 | 1.25x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 13.96 | 11.51 | 1.23x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 119.19 | 119.62 | 1.02x | 10/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 119.19 | 118.50 | 1.01x | 11/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 43.04 | 41.70 | 1.03x | 13/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 36.20 | 30.74 | 1.17x | 14/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 17.94 | 18.08 | 1.00x | 7/15 | tie |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 18.49 | 15.38 | 1.20x | 15/15 | **win** |

#### latin1-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 62.90 | 50.65 | 1.23x | 15/15 | **win** |

#### utf8-to-latin1: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 61.76 | 62.97 | 0.98x | 6/15 | tie |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 165.09 | 154.92 | 1.07x | 14/15 | **win** |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 165.09 | 165.49 | 0.98x | 3/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 42.88 | 41.32 | 1.04x | 12/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 39.77 | 28.90 | 1.39x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 30.59 | 31.23 | 0.98x | 0/15 | tie |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 19.31 | 15.27 | 1.26x | 15/15 | **win** |

#### latin1-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 107.11 | 44.30 | 2.40x | 15/15 | **win** |

#### utf8-to-latin1: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 101.24 | 91.65 | 1.08x | 12/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 27.47 | 17.16 | 1.55x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 27.47 | 22.94 | 1.18x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 12.90 | 11.66 | 1.11x | 14/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 11.92 | 8.53 | 1.40x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 9.68 | 11.41 | 0.86x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 11.64 | 5.62 | 2.08x | 15/15 | **win** |

#### latin1-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 12.98 | 11.21 | 1.18x | 15/15 | **win** |

#### utf8-to-latin1: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 14.16 | 9.20 | 1.54x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 174.64 | 126.05 | 1.39x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 174.64 | 174.95 | 1.00x | 7/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 51.21 | 40.99 | 1.21x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 28.40 | 30.89 | 0.94x | 6/15 | tie |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 18.57 | 18.53 | 1.00x | 6/15 | tie |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 18.98 | 15.35 | 1.22x | 15/15 | **win** |

#### latin1-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 82.84 | 51.47 | 1.64x | 15/15 | **win** |

#### utf8-to-latin1: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 82.99 | 89.12 | 0.96x | 5/15 | tie |

#### base64-encode: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 23.92 | 31.67 | 0.76x | 0/15 | loss |

#### base64-encode: Clever vs base64-simd

| corpus | size | Clever GB/s | base64-simd GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 23.92 | 15.91 | 1.50x | 15/15 | **win** |

#### base64-encode: Clever vs base64

| corpus | size | Clever GB/s | base64 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 23.92 | 6.34 | 3.71x | 15/15 | **win** |

#### base64-decode: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 15.72 | 19.39 | 0.81x | 0/15 | loss |

#### base64-decode: Clever vs base64-simd

| corpus | size | Clever GB/s | base64-simd GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 15.72 | 11.89 | 1.31x | 15/15 | **win** |

#### base64-decode: Clever vs base64

| corpus | size | Clever GB/s | base64 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 15.72 | 5.87 | 2.68x | 15/15 | **win** |

#### base64-encode: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 24.31 | 32.63 | 0.75x | 0/15 | loss |

#### base64-encode: Clever vs base64-simd

| corpus | size | Clever GB/s | base64-simd GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 24.31 | 16.25 | 1.50x | 15/15 | **win** |

#### base64-encode: Clever vs base64

| corpus | size | Clever GB/s | base64 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 24.31 | 6.48 | 3.70x | 15/15 | **win** |

#### base64-decode: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 15.73 | 19.17 | 0.83x | 0/15 | loss |

#### base64-decode: Clever vs base64-simd

| corpus | size | Clever GB/s | base64-simd GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 15.73 | 11.94 | 1.32x | 15/15 | **win** |

#### base64-decode: Clever vs base64

| corpus | size | Clever GB/s | base64 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 15.73 | 6.00 | 2.62x | 15/15 | **win** |

#### base64-encode: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 16.20 | 16.37 | 0.99x | 5/15 | tie |

#### base64-encode: Clever vs base64-simd

| corpus | size | Clever GB/s | base64-simd GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 16.20 | 9.57 | 1.70x | 15/15 | **win** |

#### base64-encode: Clever vs base64

| corpus | size | Clever GB/s | base64 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 16.20 | 4.90 | 3.30x | 15/15 | **win** |

#### base64-decode: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 11.25 | 6.11 | 1.85x | 15/15 | **win** |

#### base64-decode: Clever vs base64-simd

| corpus | size | Clever GB/s | base64-simd GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 11.25 | 6.96 | 1.62x | 15/15 | **win** |

#### base64-decode: Clever vs base64

| corpus | size | Clever GB/s | base64 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 11.25 | 4.16 | 2.68x | 15/15 | **win** |

#### base64-encode: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 24.43 | 31.82 | 0.77x | 0/15 | loss |

#### base64-encode: Clever vs base64-simd

| corpus | size | Clever GB/s | base64-simd GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 24.43 | 16.10 | 1.52x | 15/15 | **win** |

#### base64-encode: Clever vs base64

| corpus | size | Clever GB/s | base64 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 24.43 | 6.59 | 3.72x | 15/15 | **win** |

#### base64-decode: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 15.71 | 19.09 | 0.84x | 0/15 | loss |

#### base64-decode: Clever vs base64-simd

| corpus | size | Clever GB/s | base64-simd GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 15.71 | 12.11 | 1.29x | 15/15 | **win** |

#### base64-decode: Clever vs base64

| corpus | size | Clever GB/s | base64 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 15.71 | 6.06 | 2.59x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 14.29 | 14.28 | 0.99x | 4/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 14.29 | 14.41 | 0.98x | 4/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 9.90 | 5.68 | 1.75x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 14.78 | 14.06 | 1.07x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 9.62 | 7.71 | 1.24x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 12.29 | 12.53 | 0.99x | 3/15 | tie |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 14.35 | 14.33 | 0.98x | 5/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 14.35 | 14.51 | 0.98x | 3/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 10.51 | 5.44 | 1.92x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 17.19 | 13.07 | 1.31x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 9.77 | 7.62 | 1.29x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 14.04 | 11.98 | 1.16x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 8.18 | 7.63 | 1.06x | 14/15 | **win** |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 8.18 | 2.25 | 3.63x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 6.65 | 2.27 | 2.95x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 6.31 | 3.20 | 1.98x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 6.00 | 2.37 | 2.53x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 6.48 | 2.76 | 2.33x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 14.11 | 14.38 | 0.99x | 3/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 14.11 | 14.32 | 0.98x | 5/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 10.59 | 5.58 | 1.90x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 16.58 | 13.88 | 1.17x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 9.96 | 7.88 | 1.26x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 13.44 | 12.57 | 1.06x | 14/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 14.14 | 14.38 | 0.99x | 7/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 14.14 | 14.39 | 0.99x | 4/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 4.93 | 2.64 | 1.86x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 15.72 | 15.14 | 1.04x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 4.44 | 2.89 | 1.54x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 14.31 | 11.64 | 1.22x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 14.14 | 14.09 | 0.99x | 5/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 14.14 | 14.29 | 0.99x | 5/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 4.89 | 3.55 | 1.38x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 15.25 | 14.47 | 1.05x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 4.45 | 3.82 | 1.16x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 14.26 | 11.64 | 1.22x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 8.09 | 7.28 | 1.12x | 14/15 | **win** |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 8.09 | 2.65 | 3.01x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 5.16 | 1.98 | 2.62x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 7.83 | 2.35 | 3.35x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 4.43 | 2.24 | 1.98x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 7.81 | 2.16 | 3.71x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 14.26 | 14.45 | 0.99x | 4/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 14.26 | 14.37 | 0.99x | 4/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 5.01 | 3.18 | 1.57x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 16.02 | 15.12 | 1.05x | 14/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 4.42 | 3.51 | 1.26x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 14.72 | 12.01 | 1.23x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 13.82 | 14.06 | 0.99x | 5/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 13.82 | 14.02 | 0.99x | 2/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 2.47 | 1.14 | 2.13x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 2.49 | 1.73 | 1.43x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 2.48 | 2.42 | 1.03x | 12/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 3.86 | 1.71 | 2.22x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 14.36 | 14.51 | 0.98x | 4/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 14.36 | 14.64 | 0.98x | 3/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 2.57 | 2.82 | 0.91x | 1/15 | loss |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 2.57 | 3.50 | 0.74x | 0/15 | loss |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 2.61 | 3.56 | 0.73x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 3.87 | 3.16 | 1.21x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 8.49 | 7.44 | 1.14x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 8.49 | 2.99 | 2.80x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 2.66 | 2.19 | 1.21x | 14/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 2.65 | 2.94 | 0.89x | 0/15 | loss |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 2.75 | 2.61 | 1.06x | 12/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 2.75 | 2.11 | 1.31x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 14.45 | 14.76 | 0.98x | 0/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 14.45 | 14.77 | 0.98x | 0/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 2.52 | 2.56 | 0.98x | 6/15 | tie |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 2.55 | 3.34 | 0.77x | 0/15 | loss |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 2.57 | 2.99 | 0.86x | 0/15 | loss |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 3.77 | 2.59 | 1.48x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 14.51 | 14.72 | 0.98x | 1/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 14.51 | 14.75 | 0.99x | 2/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 5.04 | 2.71 | 1.88x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 16.54 | 15.21 | 1.08x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 4.69 | 3.00 | 1.56x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 15.03 | 12.36 | 1.21x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 14.51 | 14.75 | 0.98x | 0/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 14.51 | 14.76 | 0.98x | 0/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 5.24 | 3.61 | 1.45x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 15.53 | 15.45 | 1.01x | 13/15 | tie |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 4.78 | 3.81 | 1.26x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 14.69 | 12.40 | 1.19x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 8.37 | 7.54 | 1.10x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 8.37 | 2.59 | 3.27x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 5.46 | 1.94 | 2.80x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 8.06 | 2.46 | 3.28x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 4.67 | 2.29 | 2.05x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 8.05 | 2.53 | 3.22x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 14.63 | 14.83 | 0.99x | 0/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 14.63 | 14.83 | 0.98x | 0/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 5.31 | 3.23 | 1.64x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 16.83 | 16.33 | 1.03x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 4.65 | 3.67 | 1.27x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 15.10 | 12.40 | 1.20x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 14.61 | 14.82 | 0.99x | 0/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 14.61 | 14.82 | 0.99x | 0/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 4.48 | 2.30 | 1.96x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 10.41 | 4.41 | 2.30x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 4.25 | 2.18 | 1.94x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 7.93 | 2.78 | 2.85x | 15/15 | **win** |

#### latin1-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 11.56 | 9.21 | 1.06x | 12/15 | **win** |

#### utf8-to-latin1: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 6.21 | 2.22 | 2.81x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 14.61 | 14.75 | 0.99x | 1/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 14.61 | 14.82 | 0.99x | 0/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 7.14 | 3.19 | 2.24x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 10.69 | 12.33 | 0.85x | 0/15 | loss |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 6.21 | 2.31 | 2.69x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 11.17 | 9.09 | 1.23x | 15/15 | **win** |

#### latin1-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 12.03 | 14.40 | 0.84x | 0/15 | loss |

#### utf8-to-latin1: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 7.07 | 2.44 | 2.89x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 8.64 | 7.60 | 1.14x | 14/15 | **win** |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 8.64 | 2.76 | 3.13x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 2.87 | 1.83 | 1.57x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 4.97 | 5.37 | 0.94x | 1/15 | loss |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 2.72 | 2.39 | 1.11x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 5.33 | 3.81 | 1.39x | 15/15 | **win** |

#### latin1-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 7.75 | 3.95 | 1.96x | 15/15 | **win** |

#### utf8-to-latin1: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 3.64 | 1.89 | 1.91x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 14.57 | 14.76 | 0.99x | 1/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 14.57 | 14.77 | 0.99x | 0/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 6.35 | 2.69 | 2.36x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 10.59 | 10.52 | 1.01x | 13/15 | tie |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 5.56 | 2.16 | 2.57x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 10.43 | 8.65 | 1.25x | 15/15 | **win** |

#### latin1-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 12.06 | 13.18 | 0.91x | 0/15 | loss |

#### utf8-to-latin1: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 6.56 | 2.29 | 2.86x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 15.38 | 15.62 | 0.98x | 0/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 15.38 | 15.62 | 0.98x | 0/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 4.90 | 2.68 | 1.83x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 7.18 | 6.63 | 1.06x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 4.52 | 3.52 | 1.29x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 8.56 | 5.25 | 1.62x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 14.49 | 14.72 | 0.98x | 1/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 14.49 | 14.75 | 0.98x | 1/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 11.00 | 5.82 | 1.89x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 18.10 | 14.11 | 1.28x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 10.30 | 8.35 | 1.23x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 14.47 | 12.41 | 1.17x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 8.51 | 7.46 | 1.13x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 8.51 | 2.26 | 3.69x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 6.51 | 2.29 | 2.85x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 6.60 | 3.24 | 2.05x | 15/15 | **win** |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 6.17 | 2.39 | 2.60x | 15/15 | **win** |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 6.00 | 2.28 | 2.59x | 15/15 | **win** |

#### utf8-validate: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 15.61 | 15.80 | 0.99x | 1/15 | tie |

#### utf8-validate: Clever vs simdutf8

| corpus | size | Clever GB/s | simdutf8 GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 15.61 | 15.83 | 0.99x | 0/15 | tie |

#### utf8-to-utf16le: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 5.22 | 3.95 | 1.32x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 6.86 | 7.93 | 0.87x | 0/15 | loss |

#### utf8-to-utf32: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 4.98 | 4.91 | 1.02x | 15/15 | tie |

#### utf32-to-utf8: Clever vs simdutf

| corpus | size | Clever GB/s | simdutf GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 8.29 | 6.38 | 1.30x | 15/15 | **win** |

## WebAssembly: every row

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 11.04 | 12.38 | 0.89x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 11.04 | 14.42 | 0.77x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 11.04 | 1.20 | 9.17x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 2.51 | 3.82 | 0.66x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 2.51 | 1.75 | 1.44x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 9.27 | 13.12 | 0.70x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 1 MiB | 9.27 | 1.18 | 7.85x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 10.31 | 11.68 | 0.89x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 10.31 | 14.45 | 0.72x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 10.31 | 2.15 | 4.80x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 2.95 | 3.63 | 0.81x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 2.95 | 2.07 | 1.42x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 8.33 | 11.73 | 0.71x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 4 KiB | 8.33 | 1.28 | 6.38x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 1.79 | 1.94 | 0.92x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 1.79 | 1.85 | 0.97x | 1/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 1.79 | 1.89 | 0.95x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 0.85 | 0.89 | 0.96x | 1/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 0.85 | 0.50 | 1.67x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 1.50 | 1.63 | 0.94x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 B | 1.50 | 1.18 | 1.29x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 10.40 | 11.97 | 0.87x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 10.40 | 13.88 | 0.75x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 10.40 | 1.42 | 7.34x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 3.00 | 3.67 | 0.80x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 3.00 | 2.08 | 1.44x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 9.10 | 12.90 | 0.70x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| arabic | 64 KiB | 9.10 | 1.17 | 7.74x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 103.09 | 124.14 | 0.84x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 103.09 | 112.37 | 0.92x | 1/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 103.09 | 25.90 | 4.05x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 15.26 | 25.82 | 0.58x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 15.26 | 38.32 | 0.38x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 23.28 | 29.71 | 0.81x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 1 MiB | 23.28 | 3.02 | 7.87x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 65.63 | 76.65 | 0.86x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 65.63 | 105.57 | 0.63x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 65.63 | 24.67 | 2.62x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 13.69 | 22.00 | 0.62x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 13.69 | 19.70 | 0.69x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 19.79 | 25.36 | 0.78x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 4 KiB | 19.79 | 2.93 | 6.65x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 2.50 | 2.60 | 0.98x | 2/15 | tie |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 2.50 | 8.88 | 0.29x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 2.50 | 7.04 | 0.36x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 1.54 | 1.77 | 0.88x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 1.54 | 1.74 | 0.89x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 1.74 | 1.86 | 0.95x | 1/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 B | 1.74 | 1.58 | 1.10x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 103.67 | 127.11 | 0.81x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 103.67 | 118.04 | 0.87x | 1/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 103.67 | 26.32 | 3.87x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 15.74 | 26.13 | 0.58x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 15.74 | 23.20 | 0.68x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 22.68 | 30.08 | 0.76x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| ascii | 64 KiB | 22.68 | 2.94 | 7.72x | 15/15 | **win** |

#### base64-encode: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 17.66 | 18.58 | 0.95x | 4/15 | tie |

#### base64-encode: Clever vs base64-simd (wasm)

| corpus | size | Clever GB/s | base64-simd (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 17.66 | 11.73 | 1.52x | 15/15 | **win** |

#### base64-encode: Clever vs base64 (wasm)

| corpus | size | Clever GB/s | base64 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 17.66 | 4.09 | 4.33x | 15/15 | **win** |

#### base64-encode: Clever vs node Buffer (native)

| corpus | size | Clever GB/s | node Buffer (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 17.66 | 28.17 | 0.63x | 0/15 | loss |

#### base64-decode: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 15.01 | 14.70 | 1.02x | 13/15 | tie |

#### base64-decode: Clever vs base64-simd (wasm)

| corpus | size | Clever GB/s | base64-simd (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 15.01 | 8.58 | 1.74x | 15/15 | **win** |

#### base64-decode: Clever vs base64 (wasm)

| corpus | size | Clever GB/s | base64 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 15.01 | 3.66 | 4.09x | 15/15 | **win** |

#### base64-decode: Clever vs node Buffer (native)

| corpus | size | Clever GB/s | node Buffer (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 1 MiB | 15.01 | 16.10 | 0.94x | 1/15 | loss |

#### base64-encode: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 15.75 | 16.22 | 0.97x | 4/15 | tie |

#### base64-encode: Clever vs base64-simd (wasm)

| corpus | size | Clever GB/s | base64-simd (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 15.75 | 11.60 | 1.35x | 15/15 | **win** |

#### base64-encode: Clever vs base64 (wasm)

| corpus | size | Clever GB/s | base64 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 15.75 | 3.95 | 4.00x | 15/15 | **win** |

#### base64-encode: Clever vs node Buffer (native)

| corpus | size | Clever GB/s | node Buffer (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 15.75 | 12.87 | 1.20x | 15/15 | **win** |

#### base64-decode: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 12.44 | 13.14 | 0.96x | 2/15 | loss |

#### base64-decode: Clever vs base64-simd (wasm)

| corpus | size | Clever GB/s | base64-simd (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 12.44 | 8.59 | 1.46x | 15/15 | **win** |

#### base64-decode: Clever vs base64 (wasm)

| corpus | size | Clever GB/s | base64 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 12.44 | 3.69 | 3.35x | 15/15 | **win** |

#### base64-decode: Clever vs node Buffer (native)

| corpus | size | Clever GB/s | node Buffer (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 4 KiB | 12.44 | 8.85 | 1.42x | 15/15 | **win** |

#### base64-encode: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 1.62 | 1.71 | 0.95x | 0/15 | loss |

#### base64-encode: Clever vs base64-simd (wasm)

| corpus | size | Clever GB/s | base64-simd (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 1.62 | 4.96 | 0.33x | 0/15 | loss |

#### base64-encode: Clever vs base64 (wasm)

| corpus | size | Clever GB/s | base64 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 1.62 | 2.85 | 0.57x | 0/15 | loss |

#### base64-encode: Clever vs node Buffer (native)

| corpus | size | Clever GB/s | node Buffer (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 1.62 | 1.63 | 0.98x | 5/15 | tie |

#### base64-decode: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 1.56 | 1.65 | 0.94x | 1/15 | loss |

#### base64-decode: Clever vs base64-simd (wasm)

| corpus | size | Clever GB/s | base64-simd (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 1.56 | 3.54 | 0.44x | 0/15 | loss |

#### base64-decode: Clever vs base64 (wasm)

| corpus | size | Clever GB/s | base64 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 1.56 | 2.67 | 0.59x | 0/15 | loss |

#### base64-decode: Clever vs node Buffer (native)

| corpus | size | Clever GB/s | node Buffer (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 B | 1.56 | 1.05 | 1.50x | 15/15 | **win** |

#### base64-encode: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 17.64 | 18.33 | 0.96x | 2/15 | loss |

#### base64-encode: Clever vs base64-simd (wasm)

| corpus | size | Clever GB/s | base64-simd (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 17.64 | 11.46 | 1.52x | 15/15 | **win** |

#### base64-encode: Clever vs base64 (wasm)

| corpus | size | Clever GB/s | base64 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 17.64 | 4.06 | 4.29x | 15/15 | **win** |

#### base64-encode: Clever vs node Buffer (native)

| corpus | size | Clever GB/s | node Buffer (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 17.64 | 14.07 | 1.24x | 15/15 | **win** |

#### base64-decode: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 14.66 | 14.66 | 0.99x | 7/15 | tie |

#### base64-decode: Clever vs base64-simd (wasm)

| corpus | size | Clever GB/s | base64-simd (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 14.66 | 8.72 | 1.68x | 15/15 | **win** |

#### base64-decode: Clever vs base64 (wasm)

| corpus | size | Clever GB/s | base64 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 14.66 | 3.70 | 3.98x | 15/15 | **win** |

#### base64-decode: Clever vs node Buffer (native)

| corpus | size | Clever GB/s | node Buffer (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| b64 | 64 KiB | 14.66 | 14.53 | 1.00x | 7/15 | tie |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 10.55 | 12.11 | 0.87x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 10.55 | 13.95 | 0.75x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 10.55 | 2.00 | 5.35x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 5.16 | 6.81 | 0.75x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 5.16 | 3.40 | 1.51x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 9.42 | 11.71 | 0.80x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 1 MiB | 9.42 | 1.68 | 5.60x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 10.56 | 11.73 | 0.90x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 10.56 | 14.48 | 0.73x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 10.56 | 1.97 | 5.37x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 5.03 | 6.82 | 0.74x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 5.03 | 3.88 | 1.30x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 9.48 | 12.32 | 0.77x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 4 KiB | 9.48 | 1.80 | 5.29x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 1.83 | 2.01 | 0.91x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 1.83 | 2.05 | 0.90x | 3/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 1.83 | 2.07 | 0.89x | 3/15 | loss |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 1.25 | 1.47 | 0.85x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 1.25 | 0.58 | 2.17x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 1.40 | 1.65 | 0.85x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 B | 1.40 | 1.21 | 1.16x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 11.17 | 12.46 | 0.90x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 11.17 | 14.54 | 0.77x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 11.17 | 2.00 | 5.59x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 5.28 | 7.14 | 0.74x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 5.28 | 4.01 | 1.32x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 9.82 | 12.35 | 0.80x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cjk | 64 KiB | 9.82 | 1.74 | 5.61x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 10.98 | 12.23 | 0.90x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 10.98 | 14.22 | 0.77x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 10.98 | 1.17 | 9.40x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 2.50 | 3.80 | 0.66x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 2.50 | 1.71 | 1.45x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 8.97 | 12.78 | 0.71x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 1 MiB | 8.97 | 1.14 | 7.96x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 10.31 | 11.58 | 0.90x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 10.31 | 14.01 | 0.73x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 10.31 | 2.12 | 4.83x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 2.89 | 3.60 | 0.80x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 2.89 | 2.04 | 1.42x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 8.00 | 11.25 | 0.71x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 4 KiB | 8.00 | 1.31 | 6.11x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 1.76 | 1.92 | 0.91x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 1.76 | 1.87 | 0.93x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 1.76 | 1.90 | 0.92x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 1.13 | 1.32 | 0.86x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 1.13 | 0.51 | 2.22x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 1.46 | 1.57 | 0.93x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 B | 1.46 | 1.11 | 1.31x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 10.59 | 12.03 | 0.88x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 10.59 | 14.26 | 0.75x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 10.59 | 1.42 | 7.37x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 3.00 | 3.71 | 0.80x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 3.00 | 2.13 | 1.40x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 8.95 | 12.64 | 0.70x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| cyrillic | 64 KiB | 8.95 | 1.14 | 7.78x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 10.81 | 12.17 | 0.89x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 10.81 | 14.19 | 0.76x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 10.81 | 1.37 | 7.92x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 1.44 | 1.67 | 0.87x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 1.44 | 0.98 | 1.49x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 1.53 | 1.78 | 0.86x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 1 MiB | 1.53 | 1.00 | 1.54x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 10.05 | 11.27 | 0.90x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 10.05 | 13.85 | 0.72x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 10.05 | 2.37 | 4.23x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 1.68 | 2.05 | 0.82x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 1.68 | 1.91 | 0.88x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 1.70 | 2.11 | 0.81x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 4 KiB | 1.70 | 1.12 | 1.55x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 1.75 | 1.89 | 0.92x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 1.75 | 2.01 | 0.86x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 1.75 | 1.96 | 0.87x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 0.84 | 0.98 | 0.86x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 0.84 | 0.53 | 1.60x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 0.87 | 1.01 | 0.86x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 B | 0.87 | 1.00 | 0.87x | 1/15 | loss |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 10.67 | 12.15 | 0.88x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 10.67 | 14.12 | 0.74x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 10.67 | 1.86 | 5.62x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 1.66 | 2.10 | 0.81x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 1.66 | 1.87 | 0.91x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 1.76 | 2.16 | 0.81x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| emoji | 64 KiB | 1.76 | 1.00 | 1.77x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 10.68 | 12.14 | 0.88x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 10.68 | 14.18 | 0.74x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 10.68 | 1.15 | 9.27x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 2.38 | 3.64 | 0.65x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 2.38 | 1.63 | 1.44x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 8.71 | 12.37 | 0.71x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 1 MiB | 8.71 | 1.10 | 8.00x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 9.98 | 11.25 | 0.90x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 9.98 | 13.87 | 0.72x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 9.98 | 2.03 | 4.92x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 2.86 | 3.54 | 0.82x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 2.86 | 1.98 | 1.44x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 7.63 | 10.90 | 0.70x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 4 KiB | 7.63 | 1.29 | 5.87x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 1.76 | 1.93 | 0.91x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 1.76 | 1.86 | 0.95x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 1.76 | 1.89 | 0.94x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 1.11 | 1.26 | 0.88x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 1.11 | 0.50 | 2.22x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 1.45 | 1.60 | 0.90x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 B | 1.45 | 1.13 | 1.28x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 10.63 | 11.90 | 0.88x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 10.63 | 13.85 | 0.76x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 10.63 | 1.40 | 7.65x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 2.97 | 3.70 | 0.81x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 2.97 | 2.06 | 1.44x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 8.88 | 12.60 | 0.70x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| greek | 64 KiB | 8.88 | 1.14 | 7.67x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 10.82 | 12.09 | 0.89x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 10.82 | 14.05 | 0.76x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 10.82 | 1.21 | 8.75x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 2.48 | 3.16 | 0.80x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 2.48 | 1.39 | 1.77x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 4.47 | 5.42 | 0.83x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 1 MiB | 4.47 | 1.48 | 2.98x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 10.30 | 11.35 | 0.91x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 10.30 | 14.18 | 0.73x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 10.30 | 3.37 | 3.06x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 3.18 | 4.20 | 0.75x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 3.18 | 1.69 | 1.87x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 5.19 | 7.47 | 0.70x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 4 KiB | 5.19 | 2.71 | 1.92x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 1.73 | 1.91 | 0.92x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 1.73 | 2.42 | 0.72x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 1.73 | 2.46 | 0.69x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 0.96 | 0.95 | 1.04x | 12/15 | **win** |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 0.96 | 0.48 | 2.01x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 1.24 | 1.40 | 0.88x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 B | 1.24 | 1.61 | 0.77x | 0/15 | loss |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 10.94 | 12.10 | 0.90x | 1/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 10.94 | 14.34 | 0.76x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 10.94 | 3.01 | 3.63x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 3.30 | 4.27 | 0.77x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 3.30 | 1.70 | 1.95x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 5.44 | 7.97 | 0.68x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| latin | 64 KiB | 5.44 | 2.22 | 2.40x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 11.34 | 12.76 | 0.88x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 11.34 | 15.03 | 0.76x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 11.34 | 1.48 | 7.61x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 2.60 | 3.57 | 0.73x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 2.60 | 1.68 | 1.55x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 4.33 | 5.56 | 0.78x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 1 MiB | 4.33 | 1.13 | 3.85x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 9.89 | 11.09 | 0.90x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 9.89 | 13.73 | 0.73x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 9.89 | 1.88 | 5.29x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 4.84 | 6.49 | 0.75x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 4.84 | 3.73 | 1.30x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 8.86 | 11.29 | 0.79x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 4 KiB | 8.86 | 1.73 | 5.16x | 15/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 1.77 | 1.94 | 0.92x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 1.77 | 2.02 | 0.86x | 2/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 1.77 | 2.10 | 0.85x | 2/15 | loss |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 1.19 | 1.41 | 0.85x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 1.19 | 0.56 | 2.12x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 1.34 | 1.58 | 0.85x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 B | 1.34 | 1.26 | 1.06x | 14/15 | **win** |

#### utf8-validate: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 11.21 | 12.73 | 0.89x | 0/15 | loss |

#### utf8-validate: Clever vs simdutf8 (wasm)

| corpus | size | Clever GB/s | simdutf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 11.21 | 14.99 | 0.76x | 0/15 | loss |

#### utf8-validate: Clever vs std::str::from_utf8 (wasm)

| corpus | size | Clever GB/s | std::str::from_utf8 (wasm) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 11.21 | 2.16 | 5.15x | 15/15 | **win** |

#### utf8-to-utf16le: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 2.98 | 3.76 | 0.79x | 0/15 | loss |

#### utf8-to-utf16le: Clever vs node TextDecoder (native)

| corpus | size | Clever GB/s | node TextDecoder (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 2.98 | 2.56 | 1.15x | 15/15 | **win** |

#### utf16le-to-utf8: Clever vs clever-llvm

| corpus | size | Clever GB/s | clever-llvm GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 4.21 | 5.29 | 0.79x | 0/15 | loss |

#### utf16le-to-utf8: Clever vs node TextEncoder.encodeInto (native)

| corpus | size | Clever GB/s | node TextEncoder.encodeInto (native) GB/s | speedup | Clever faster | verdict |
|---|---|---:|---:|---:|---:|---|
| mixed | 64 KiB | 4.21 | 1.25 | 3.37x | 15/15 | **win** |
