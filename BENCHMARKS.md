# Benchmarks

Clever's Zstandard against libzstd 1.5.7, in process, on one machine. The numbers are for
round 2: the code of the commit "Encoder: candidates compared 8 bytes at once", whose
`zstd/` tree is `4e54d240f2`. The raw log is `bench/results/round2-2026-11-23.txt`. Round 1
(commit `6dd064c`, `zstd/` tree `e145757bf7`) is beside it, and `bench/run.sh` reproduces
either.

**Summary.**
- **Decompression:** libzstd is faster on 46 of 48 frames. Clever runs at 0.67–1.02 of its
  speed, median 0.855 (round 1: 0.817).
  - On binary code at level 19, Clever's speed equals libzstd's: bin-1m 1.02 of
    `ZSTD_decompressDCtx` and 0.99 of `ZSTD_decompress`; bin-4m 1.01 and 1.00. That is
    within the run's noise, so it is a tie, not a win.
- **Compression:** at equal ratio libzstd is faster everywhere except json-64k at levels 9
  and 19.
  - Clever's level 1 runs at 0.45–0.56 of libzstd's speed (round 1: 0.43–0.52), and level 3
    at 0.35–0.66 (round 1: 0.34–0.63). Ratios range from 7% lower to 0.7% higher.
  - Clever's levels 16–19 are faster than libzstd's but compress 4–13% worse. Clever has
    no optimal parser, so that is not a like-for-like comparison.
- **WebAssembly:** Clever's verified direct emitter trails the LLVM route on all 16
  workloads. It is within 3% on source-code decompression and 10–53% slower elsewhere.
  - In round 1 it was 1–4% ahead on source-code decompression. Since then the direct route
    went from 972 and 1,004 MB/s to 950 and 973, and LLVM from 959 and 971 to 974 and 993.
    That is a 2–3% swing each way, close to the noise, and its cause was not established.

## Round 2 against round 1

| | round 1 (`zstd/` e145757bf7) | round 2 (`zstd/` 4e54d240f2) |
|---|---:|---:|
| decompression, median over 48 frames | 0.817 | 0.855 |
| decompression, by corpus: bin / src / mixed / json | 0.87 / 0.83 / 0.81 / 0.77 | 0.92 / 0.87 / 0.84 / 0.80 |
| decompression, best frame | 0.96 | 1.02 (a tie) |
| compression level 1, same level | 0.43–0.52 | 0.45–0.56 |
| compression level 3, same level | 0.34–0.63 | 0.35–0.66 |
| compression level 9, same level (only `putSeq`'s literal copy changed: about the noise floor) | 0.36–1.09 | 0.34–1.05 |

**What changed.**
- **Decoder:** the first 32 bytes of literals and the first 16 of a match (offset 8 or more)
  are copied inline. Only longer runs reach a copy loop.
  - Read the gains against the level-9 compression row. Its only change is `putSeq`'s
    literal copy, a few percent of its time, and its range still moved by about 0.02–0.04.
- **Encoder:** every candidate is compared 8 bytes at once against the word already loaded,
  and `matchLen` is called only past 8 equal bytes. Short literal runs are copied as
  vectors instead of `memcpy`. The frames are byte-identical to round 1's: 292 frames, 73
  inputs at levels 1–4, compared with `cmp`.

**Tried and rejected.**
- **A fused decode-and-execute sequence loop** (libzstd's shape) was slower on source code:
  0.82 → 0.64 of libzstd, in the same process. It was slightly faster on JSON (0.71 →
  0.74).
  - That version kept `execSeq`'s per-sequence checks. Its generated loop spills the FSE
    states and table bases to the stack.
  - Why it lost was not established. One plausible cause: a mispredicted copy branch also
    stalls the next sequence's FSE states, which the batched loop computes ahead.
- **Unchecked hash-table access in the parsers** (`htab[h]` instead of `tabGet`/`tabSet`'s
  own checks) did not prove, so the self-checked accesses stay. Two attempts:
  - Proving it from the entry check `cw.len - CW_FIXED >= 4 * 2^hl`: the fact engine
    cannot bound `x & (2^hl - 1)` against that.
  - An index helper with `ensures result < 2^hl`: the kernel proved it, but even built with
    `--use-proofs` the table accesses kept their bounds sites.

## Summary tables

**Decompression** (Clever / libzstd DCtx speed; above 1 means Clever is faster):

| | level 1 | level 3 | level 9 | level 19 |
|---|---:|---:|---:|---:|
| median | 0.81 | 0.85 | 0.86 | 0.89 |
| range | 0.72–0.92 | 0.67–0.98 | 0.80–0.94 | 0.72–1.02 |

By corpus (median over its levels and sizes): bin 0.92, json 0.80, mixed 0.84, src 0.87; over all 48 frames: 0.855.

**Compression** (Clever / libzstd):

| | level 1 | level 3 | level 9 | level 19 |
|---|---:|---:|---:|---:|
| speed at the same level | 0.45–0.56 | 0.35–0.66 | 0.34–1.05 | 1.07–19.82 |
| Clever's ratio vs libzstd's, same level | -5.8%–+0.7% | -7.0%–-0.2% | -7.3%–+4.5% | -13.2%–-4.0% |
| speed against libzstd's lowest level reaching Clever's ratio | 0.45–0.69 | 0.18–0.66 | 0.05–11.78 | 0.02–4.50 |

At equal or better ratio, Clever is faster on: json-64k L9 (11.78), json-64k L19 (4.50).

**Wins, ties and losses.**
- **Wins.**
  - At equal or better ratio: json-64k at level 9 (5.795 against libzstd's 5.55, ahead
    of every libzstd level up to 14), 11.8× faster than libzstd's level 15. Clever's level
    19 on that input is 4.5× faster than libzstd's level 15.
  - At the same level, src-64k at level 9 is 1.05× libzstd's speed, at a ratio 1.7% lower.
- **Ties.**
  - Decompression of bin-1m and bin-4m at level 19 (1.00–1.02).
  - mixed-64k compression at level 9 (0.97, at a ratio 3.4% lower).
  - Source-code decompression on the direct Wasm route (1.01–1.03 of LLVM's time).
- **Losses.**
  - Everything else, in every table below.
  - At level 19, libzstd's btultra parser compresses 4–13% better.
  - On JSON, libzstd's level 1 compresses better than its own levels 3 and 9, so matching
    libzstd's ratio there means matching its fastest level.

## Setup

| | |
|---|---|
| Host | Apple M5 Max (18 cores), 48 GiB, macOS 27.3; shared with other work, so load averages are noted |
| Load | The run started after the 1-min load stayed below 6 for two minutes; it was 3.5 at the start and 3.1 at the end. The host lock (`tools/heavy.sh`) kept other heavy jobs off while each section ran |
| Clever | `../cleverlang/.lake/build/bin/clever`, sha256 `a05edc33…c75514` (the binary tests/unit/clever.lock records; other work rebuilds it, but `dist/` regenerates byte for byte across those builds), `CLEVER_TV=strict` |
| C | Clever's `clever c` output and the harnesses: Apple clang 21.0.0, `-O3 -mcpu=native` |
| libzstd | 1.5.7, Homebrew's prebuilt bottle (`/opt/homebrew/lib/libzstd.dylib`, its own build flags), through the C API |
| Wasm | Node v24.14.1 (V8); `clever wasm` (LLVM) and `clever wasm --direct` |

**Method.**
- **Decompression** compares `clever_zstd_decompress_ws` (workspace reused) against
  `ZSTD_decompressDCtx` (DCtx reused) and `ZSTD_decompress`. The frames come from the
  `zstd` CLI at levels 1, 3, 9 and 19, with its default checksum.
- **Compression** compares `clever_zstd_compress_ws` against `ZSTD_compressCCtx` (CCtx
  reused), both without a checksum.
  - libzstd is timed at the same level, and at its lowest level whose ratio on that input
    reaches Clever's. That second column compares speed at equal ratio.
- **Timing:** in each round the implementations alternate, the order changing every round.
  Each runs back to back for at least 100 ms, and its time is the mean per call. A row is
  the median of 15 rounds.
- **Correctness:** every output is checked against the other implementation's before
  timing.
- **Wasm:** the same scheme in one Node process, with the two modules alternating.

**Corpus** (`bench/corpus.py`, from pinned public sources; SHA-256 in the raw log):
- **src:** cleverlang's sources at 8fcf470c (`git archive` of Clever/, lib/, docs/).
- **json:** cleverlang's JSON test vectors, all of them (2.8 MB; json-4m is that size).
- **bin:** Lean 4.34.0's `libleanshared.dylib`, a machine-code binary.
- **mixed:** 16 KiB pieces of the three in turn.
- **Sizes:** the first 64 KiB, 1 MiB and 4 MiB of each.

## Where the time goes

`sample` (3 s at 1 kHz) on round 1's code, as shares of the samples. Round 2
was not re-profiled.
`execSequences` includes the sequence decoding and execution inlined into it, and
`writeBlock` includes the parser inlined into it.

| Workload | Profile |
|---|---|
| decompress json-1m, level 19 | execSequences 35%, Huffman 4-stream (two-symbol 24%, one-symbol 15%), XXH64 stripes 12%, FSE table builds 4% |
| decompress bin-1m, level 1 | execSequences 70%, Huffman 4-stream 18%, XXH64 5%, FSE table builds 4% |
| decompress src-1m, level 3 | execSequences 88%, XXH64 4%, Huffman 4%, FSE table builds 3% |
| compress src-1m, level 1 | parser and block (`writeBlock`) 78%, `matchLen` 13%, Huffman streams 5%, memmove 3% |
| compress src-1m, level 3 | parser and block 89%, `matchLen` 7%, memmove 2% |
| compress src-1m, level 9 | `chainSearch` 77%, parser and block 15%, `matchLen` 7% |

- **Decompression.**
  - Sequence decoding and execution dominate wherever literals are few. On JSON the
    Huffman loops take about 40%.
  - The two-symbol loop still checks each step's output position. Proving those stores
    from the loop condition alone means writing all 16 steps out, which is the next step
    for JSON.
- **Compression.**
  - The parsers are inlined into one large `compressWs`. In their hot loops the hash
    shifts, the mask and the multiplier are reloaded or rematerialized (register
    pressure), and every table access keeps its own two-compare check.
  - libzstd's loop holds fewer live values and no checks. Closing this needs either
    keeping each parser out of line or table accesses the fact engine can prove without
    a check.

## Full results (round 2)

### Decompression (MB/s of output)

| Input | Level | Ratio | Clever | libzstd DCtx | libzstd one-shot | Clever / DCtx |
|---|---:|---:|---:|---:|---:|---:|
| bin-1m | 1 | 3.52 | 1,784 | 1,991 | 2,026 | 0.900 |
| bin-1m | 3 | 3.88 | 1,788 | 1,907 | 1,927 | 0.933 |
| bin-1m | 9 | 4.23 | 1,895 | 2,119 | 2,160 | 0.905 |
| bin-1m | 19 | 4.75 | 1,675 | 1,651 | 1,686 | 1.023 |
| bin-4m | 1 | 3.63 | 1,672 | 1,826 | 1,856 | 0.917 |
| bin-4m | 3 | 4.08 | 1,724 | 1,760 | 1,796 | 0.982 |
| bin-4m | 9 | 4.55 | 1,830 | 1,978 | 2,016 | 0.935 |
| bin-4m | 19 | 5.14 | 1,632 | 1,594 | 1,629 | 1.011 |
| bin-64k | 1 | 2.90 | 1,579 | 1,959 | 1,948 | 0.809 |
| bin-64k | 3 | 2.99 | 1,577 | 1,939 | 1,930 | 0.813 |
| bin-64k | 9 | 3.16 | 1,555 | 1,887 | 1,881 | 0.825 |
| bin-64k | 19 | 3.53 | 1,332 | 1,601 | 1,592 | 0.831 |
| json-1m | 1 | 5.32 | 3,500 | 4,423 | 4,426 | 0.791 |
| json-1m | 3 | 5.05 | 2,896 | 3,474 | 3,608 | 0.818 |
| json-1m | 9 | 5.21 | 2,869 | 3,417 | 3,411 | 0.839 |
| json-1m | 19 | 5.68 | 3,713 | 5,161 | 5,162 | 0.719 |
| json-4m | 1 | 4.24 | 3,069 | 3,791 | 3,830 | 0.805 |
| json-4m | 3 | 4.12 | 2,275 | 2,738 | 2,767 | 0.832 |
| json-4m | 9 | 4.10 | 2,145 | 2,489 | 2,503 | 0.866 |
| json-4m | 19 | 4.50 | 2,869 | 3,892 | 4,004 | 0.729 |
| json-64k | 1 | 5.49 | 2,715 | 3,661 | 3,642 | 0.741 |
| json-64k | 3 | 5.48 | 2,667 | 3,584 | 3,566 | 0.744 |
| json-64k | 9 | 5.55 | 2,607 | 3,280 | 3,253 | 0.795 |
| json-64k | 19 | 6.03 | 2,791 | 3,865 | 3,850 | 0.721 |
| mixed-1m | 1 | 3.23 | 1,546 | 2,042 | 2,075 | 0.764 |
| mixed-1m | 3 | 3.78 | 1,574 | 1,895 | 1,909 | 0.839 |
| mixed-1m | 9 | 4.11 | 1,646 | 2,032 | 2,057 | 0.813 |
| mixed-1m | 19 | 4.37 | 1,443 | 1,603 | 1,628 | 0.906 |
| mixed-4m | 1 | 3.19 | 1,480 | 1,883 | 1,926 | 0.789 |
| mixed-4m | 3 | 3.86 | 1,445 | 1,710 | 1,752 | 0.855 |
| mixed-4m | 9 | 4.26 | 1,540 | 1,839 | 1,877 | 0.840 |
| mixed-4m | 19 | 4.55 | 1,436 | 1,570 | 1,601 | 0.918 |
| mixed-64k | 1 | 2.46 | 1,360 | 1,887 | 1,877 | 0.719 |
| mixed-64k | 3 | 2.60 | 1,215 | 1,820 | 1,813 | 0.667 |
| mixed-64k | 9 | 2.78 | 1,480 | 1,744 | 1,740 | 0.848 |
| mixed-64k | 19 | 2.97 | 1,251 | 1,438 | 1,436 | 0.870 |
| src-1m | 1 | 3.37 | 1,753 | 2,019 | 2,034 | 0.874 |
| src-1m | 3 | 3.80 | 1,617 | 1,838 | 1,835 | 0.887 |
| src-1m | 9 | 4.30 | 1,722 | 1,978 | 1,980 | 0.872 |
| src-1m | 19 | 4.68 | 1,651 | 1,851 | 1,861 | 0.896 |
| src-4m | 1 | 3.52 | 1,662 | 1,921 | 1,932 | 0.865 |
| src-4m | 3 | 3.93 | 1,573 | 1,782 | 1,799 | 0.882 |
| src-4m | 9 | 4.57 | 1,705 | 1,963 | 2,011 | 0.863 |
| src-4m | 19 | 5.10 | 1,702 | 1,949 | 1,982 | 0.872 |
| src-64k | 1 | 2.92 | 1,525 | 1,819 | 1,814 | 0.838 |
| src-64k | 3 | 3.11 | 1,435 | 1,669 | 1,667 | 0.857 |
| src-64k | 9 | 3.36 | 1,426 | 1,613 | 1,614 | 0.881 |
| src-64k | 19 | 3.48 | 1,329 | 1,497 | 1,494 | 0.887 |

Median Clever / DCtx over 48 frames: 0.855 (min 0.667, max 1.023).

### Compression (MB/s of input)

At the same level, and against libzstd's lowest level whose ratio on that input is at least Clever's.

| Input | Level | Clever MB/s | Clever ratio | libzstd MB/s | libzstd ratio | Clever / libzstd speed | libzstd at >= Clever's ratio | Clever / that speed |
|---|---:|---:|---:|---:|---:|---:|---|---:|
| bin-1m | 1 | 448.2 | 3.347 | 915.7 | 3.516 | 0.491 | L1 (3.516), 932.9 MB/s | 0.480 |
| bin-1m | 3 | 320.8 | 3.752 | 688.9 | 3.882 | 0.466 | L2 (3.775), 721.9 MB/s | 0.445 |
| bin-1m | 9 | 46.4 | 4.186 | 120.2 | 4.232 | 0.396 | L8 (4.229), 124.2 MB/s | 0.380 |
| bin-1m | 19 | 14.3 | 4.228 | 7.6 | 4.744 | 1.990 | L8 (4.229), 130.3 MB/s | 0.115 |
| bin-4m | 1 | 442.4 | 3.447 | 879.5 | 3.638 | 0.504 | L1 (3.638), 887.6 MB/s | 0.503 |
| bin-4m | 3 | 358.8 | 3.897 | 667.0 | 4.076 | 0.539 | L2 (3.923), 740.1 MB/s | 0.484 |
| bin-4m | 9 | 43.0 | 4.378 | 125.5 | 4.557 | 0.344 | L6 (4.397), 195.5 MB/s | 0.220 |
| bin-4m | 19 | 6.5 | 4.554 | 5.6 | 5.144 | 1.068 | L9 (4.557), 122.4 MB/s | 0.053 |
| bin-64k | 1 | 547.3 | 2.730 | 1,091.2 | 2.898 | 0.501 | L1 (2.898), 1,094.2 MB/s | 0.500 |
| bin-64k | 3 | 402.6 | 2.933 | 946.8 | 2.988 | 0.426 | L3 (2.988), 951.0 MB/s | 0.424 |
| bin-64k | 9 | 101.3 | 3.055 | 133.1 | 3.165 | 0.761 | L5 (3.104), 343.6 MB/s | 0.292 |
| bin-64k | 19 | 58.8 | 3.059 | 7.9 | 3.526 | 7.428 | L5 (3.104), 345.3 MB/s | 0.172 |
| json-1m | 1 | 898.3 | 5.192 | 1,970.2 | 5.319 | 0.454 | L1 (5.319), 1,988.3 MB/s | 0.454 |
| json-1m | 3 | 361.7 | 5.017 | 1,015.7 | 5.051 | 0.355 | L1 (5.319), 1,949.4 MB/s | 0.183 |
| json-1m | 9 | 144.0 | 5.184 | 234.0 | 5.206 | 0.625 | L1 (5.319), 1,939.0 MB/s | 0.074 |
| json-1m | 19 | 56.0 | 5.199 | 5.3 | 5.680 | 10.112 | L1 (5.319), 1,956.8 MB/s | 0.028 |
| json-4m | 1 | 796.1 | 4.099 | 1,739.8 | 4.271 | 0.462 | L1 (4.271), 1,742.8 MB/s | 0.450 |
| json-4m | 3 | 352.4 | 4.081 | 768.9 | 4.119 | 0.459 | L1 (4.271), 1,712.2 MB/s | 0.205 |
| json-4m | 9 | 87.1 | 4.148 | 199.2 | 4.100 | 0.434 | L1 (4.271), 1,716.8 MB/s | 0.051 |
| json-4m | 19 | 31.3 | 4.093 | 5.8 | 4.498 | 5.228 | L1 (4.271), 1,722.8 MB/s | 0.018 |
| json-64k | 1 | 927.0 | 5.354 | 1,810.1 | 5.492 | 0.509 | L1 (5.492), 1,814.9 MB/s | 0.510 |
| json-64k | 3 | 538.2 | 5.428 | 1,374.3 | 5.477 | 0.392 | L1 (5.492), 1,818.6 MB/s | 0.296 |
| json-64k | 9 | 215.7 | 5.795 | 246.7 | 5.548 | 0.874 | L15 (5.948), 18.3 MB/s | 11.778 |
| json-64k | 19 | 80.9 | 5.789 | 4.1 | 6.031 | 19.817 | L15 (5.948), 18.0 MB/s | 4.502 |
| mixed-1m | 1 | 472.6 | 3.208 | 936.6 | 3.225 | 0.499 | L1 (3.225), 951.7 MB/s | 0.487 |
| mixed-1m | 3 | 290.5 | 3.572 | 578.5 | 3.799 | 0.503 | L3 (3.799), 581.7 MB/s | 0.502 |
| mixed-1m | 9 | 68.7 | 3.896 | 132.6 | 4.147 | 0.518 | L5 (3.987), 265.8 MB/s | 0.267 |
| mixed-1m | 19 | 33.0 | 3.909 | 7.5 | 4.380 | 4.405 | L5 (3.987), 266.5 MB/s | 0.124 |
| mixed-4m | 1 | 472.2 | 3.188 | 893.1 | 3.190 | 0.528 | L1 (3.190), 903.2 MB/s | 0.524 |
| mixed-4m | 3 | 346.5 | 3.628 | 545.1 | 3.901 | 0.635 | L3 (3.901), 548.4 MB/s | 0.631 |
| mixed-4m | 9 | 59.3 | 3.999 | 133.9 | 4.315 | 0.442 | L5 (4.100), 262.5 MB/s | 0.226 |
| mixed-4m | 19 | 14.2 | 4.098 | 6.5 | 4.578 | 2.157 | L5 (4.100), 260.2 MB/s | 0.055 |
| mixed-64k | 1 | 529.1 | 2.452 | 1,053.9 | 2.461 | 0.503 | L1 (2.461), 1,053.3 MB/s | 0.502 |
| mixed-64k | 3 | 350.3 | 2.586 | 804.7 | 2.596 | 0.435 | L3 (2.596), 804.9 MB/s | 0.436 |
| mixed-64k | 9 | 134.4 | 2.688 | 140.0 | 2.783 | 0.965 | L5 (2.729), 291.4 MB/s | 0.457 |
| mixed-64k | 19 | 83.4 | 2.688 | 8.0 | 2.975 | 10.439 | L5 (2.729), 292.1 MB/s | 0.287 |
| src-1m | 1 | 385.2 | 3.395 | 712.4 | 3.371 | 0.543 | L2 (3.579), 565.9 MB/s | 0.682 |
| src-1m | 3 | 306.7 | 3.773 | 518.2 | 3.805 | 0.593 | L3 (3.805), 532.1 MB/s | 0.575 |
| src-1m | 9 | 54.8 | 4.299 | 118.1 | 4.301 | 0.460 | L9 (4.301), 119.0 MB/s | 0.459 |
| src-1m | 19 | 19.0 | 4.327 | 8.8 | 4.682 | 2.158 | L10 (4.329), 94.0 MB/s | 0.202 |
| src-4m | 1 | 386.8 | 3.525 | 695.5 | 3.517 | 0.557 | L2 (3.696), 557.8 MB/s | 0.693 |
| src-4m | 3 | 318.3 | 3.887 | 478.5 | 3.927 | 0.662 | L3 (3.927), 479.3 MB/s | 0.657 |
| src-4m | 9 | 36.6 | 4.526 | 107.3 | 4.567 | 0.340 | L8 (4.547), 109.6 MB/s | 0.335 |
| src-4m | 19 | 7.7 | 4.645 | 6.8 | 5.100 | 1.106 | L11 (4.648), 62.6 MB/s | 0.122 |
| src-64k | 1 | 534.6 | 2.940 | 988.2 | 2.919 | 0.541 | L2 (2.995), 810.9 MB/s | 0.656 |
| src-64k | 3 | 403.5 | 3.105 | 781.3 | 3.111 | 0.518 | L3 (3.111), 781.2 MB/s | 0.516 |
| src-64k | 9 | 121.1 | 3.307 | 115.7 | 3.365 | 1.053 | L6 (3.314), 220.2 MB/s | 0.550 |
| src-64k | 19 | 94.8 | 3.309 | 8.4 | 3.479 | 11.285 | L6 (3.314), 218.5 MB/s | 0.435 |

### WebAssembly: `clever wasm --direct` against the LLVM route (Node/V8)

| Workload | Input | direct MB/s | LLVM MB/s | direct / LLVM time |
|---|---|---:|---:|---:|
| decompress | src-1m.3.zst | 950 | 974 | 1.027 |
| decompress | src-1m.19.zst | 973 | 993 | 1.011 |
| compress L1 | src-1m | 250 | 315 | 1.273 |
| compress L3 | src-1m | 211 | 253 | 1.218 |
| decompress | json-1m.3.zst | 1,808 | 2,139 | 1.203 |
| decompress | json-1m.19.zst | 2,253 | 2,990 | 1.324 |
| compress L1 | json-1m | 510 | 785 | 1.534 |
| compress L3 | json-1m | 250 | 314 | 1.249 |
| decompress | bin-1m.3.zst | 979 | 1,243 | 1.276 |
| decompress | bin-1m.19.zst | 906 | 1,160 | 1.283 |
| compress L1 | bin-1m | 280 | 369 | 1.315 |
| compress L3 | bin-1m | 224 | 279 | 1.243 |
| decompress | mixed-4m.3.zst | 847 | 977 | 1.154 |
| decompress | mixed-4m.19.zst | 817 | 899 | 1.096 |
| compress L1 | mixed-4m | 296 | 396 | 1.339 |
| compress L3 | mixed-4m | 230 | 292 | 1.269 |
