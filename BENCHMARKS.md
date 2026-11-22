# Benchmarks

Clever's Zstandard against libzstd 1.5.7, in process, on one machine. The numbers are for
commit `c4f20eb`; later commits change only tests and docs. The raw log is
`bench/results/2026-11-22-c4f20eb.txt`, and `bench/run.sh` reproduces it.

**Summary.**
- **Decompression:** libzstd is faster on every frame. Clever runs at 0.65–0.96 of its
  speed, median 0.82.
- **Compression:** at equal ratio libzstd is faster everywhere except json-64k at levels 9
  and 19. Clever's levels 1–3 run at 0.34–0.63 of libzstd's speed at the same level, with
  ratios 7% lower to 0.7% higher.
- **Clever's levels 16–19** are faster than libzstd's but compress 4–13% worse. Clever has
  no optimal parser, so that is not a like-for-like comparison.
- **WebAssembly:** Clever's verified direct emitter trails the LLVM route on 14 of 16
  workloads. It is 0.96–0.99 of LLVM's time on source-code decompression and 1.06–1.52 on
  the rest.

## Setup

| | |
|---|---|
| Host | Apple M5 Max (18 cores), 48 GiB, macOS 27.3; shared with other work, so load averages are noted |
| Load | 1-min load 5.2 when the run started, 1.6 when it ended. The host lock (`tools/heavy.sh`) kept other heavy jobs off while each section ran |
| Clever | `../cleverlang/.lake/build/bin/clever`, sha256 `696d4c01…78d1f` (cleverlang 8fcf470c line; the binary that tests/unit/clever.lock records), `CLEVER_TV=strict` |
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

## Summary

**Decompression** (Clever / libzstd DCtx speed; above 1 means Clever is faster):

| | level 1 | level 3 | level 9 | level 19 |
|---|---:|---:|---:|---:|
| median over the 12 inputs | 0.79 | 0.82 | 0.82 | 0.84 |
| range | 0.70–0.87 | 0.65–0.92 | 0.77–0.87 | 0.71–0.96 |

By corpus the medians are: bin 0.87, src 0.83, mixed 0.81 and json 0.77. JSON has the most
sequences and literals per byte, so it loses most.

**Compression** (Clever / libzstd speed):

| | level 1 | level 3 | level 9 | level 19 |
|---|---:|---:|---:|---:|
| same level: speed | 0.43–0.52 | 0.34–0.63 | 0.37–1.09 | 1.09–20 (not comparable: ratio 4–13% lower) |
| same level: Clever's ratio vs libzstd's | −5.8% to +0.7% | −7.0% to −0.2% | −7.3% to +4.5% | −13% to −4% |
| libzstd at its lowest level reaching Clever's ratio | 0.43–0.65 | 0.18–0.63 | 0.05–0.57, and 11.8 on json-64k | 0.02–0.45, and 4.5 on json-64k |

- **Wins.**
  - Level 9 on json-64k compresses better than libzstd at every level up to 14 (5.795).
    libzstd first matches that ratio at level 15, which is 11.8× slower.
  - Clever's level 19 on that input (5.789) is 4.5× faster than libzstd's level 15.
  - On src-64k at level 9, Clever is 1.09× libzstd's speed at the same level, at a ratio
    1.7% lower.
  - On src inputs, Clever's level 1 ratio is slightly better than libzstd's (+0.2–0.7%).
- **Ties.**
  - Level 9 on mixed-64k matches libzstd's speed (0.99) at a ratio 3.4% lower.
- **Losses.**
  - Everything else.
  - At level 19, libzstd's btultra parser compresses 4–13% better. Matching that needs an
    optimal parser, which Clever does not have.
  - On JSON, libzstd's level 1 compresses better than its own levels 3 and 9. Matching
    libzstd's ratio there therefore means matching its fastest level, which makes the
    Clever/libzstd column small.

**WebAssembly** (`clever wasm --direct` / LLVM route time; below 1 means direct is faster):

| | src-1m | json-1m | bin-1m | mixed-4m |
|---|---:|---:|---:|---:|
| decompress L3 frame | 0.985 | 1.183 | 1.211 | 1.110 |
| decompress L19 frame | 0.959 | 1.288 | 1.196 | 1.058 |
| compress L1 | 1.326 | 1.517 | 1.359 | 1.393 |
| compress L3 | 1.217 | 1.254 | 1.251 | 1.272 |

The direct emitter is 1–4% faster on source-code decompression and 6–52% slower elsewhere.
The encoder's hash and match loops are where it trails most.

## Where the time goes

`sample` (3 s at 1 kHz) on the benchmarked code, as shares of the samples.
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

- **Decompression.** Sequence decoding and execution dominate wherever literals are few.
  - The decoder decodes 128 sequences into the workspace, then executes them.
  - A fused loop, decoding and executing each sequence in turn as libzstd does, was tried
    and measured. It is slower on source code (0.64 vs 0.82 of libzstd) and slightly
    faster on JSON (0.74 vs 0.71). Inside one loop, every mispredicted copy branch also
    stalls the FSE-state chain of the next sequence's decoding.
- **Compression.** The match loops dominate; `matchLen` is an out-of-line call per
  candidate.

## Full results

### Decompression (MB/s of output)

| Input | Level | Ratio | Clever | libzstd DCtx | libzstd one-shot | Clever / DCtx |
|---|---:|---:|---:|---:|---:|---:|
| bin-1m | 1 | 3.52 | 1,662 | 1,938 | 1,977 | 0.851 |
| bin-1m | 3 | 3.88 | 1,654 | 1,873 | 1,898 | 0.872 |
| bin-1m | 9 | 4.23 | 1,775 | 2,099 | 2,140 | 0.851 |
| bin-1m | 19 | 4.75 | 1,529 | 1,631 | 1,694 | 0.933 |
| bin-4m | 1 | 3.63 | 1,557 | 1,772 | 1,792 | 0.873 |
| bin-4m | 3 | 4.08 | 1,601 | 1,752 | 1,773 | 0.918 |
| bin-4m | 9 | 4.55 | 1,724 | 1,970 | 1,994 | 0.874 |
| bin-4m | 19 | 5.14 | 1,527 | 1,587 | 1,606 | 0.958 |
| bin-64k | 1 | 2.90 | 1,516 | 1,960 | 1,948 | 0.774 |
| bin-64k | 3 | 2.99 | 1,512 | 1,937 | 1,931 | 0.779 |
| bin-64k | 9 | 3.16 | 1,476 | 1,880 | 1,887 | 0.787 |
| bin-64k | 19 | 3.53 | 1,235 | 1,599 | 1,593 | 0.772 |
| json-1m | 1 | 5.32 | 3,458 | 4,446 | 4,467 | 0.771 |
| json-1m | 3 | 5.05 | 2,782 | 3,653 | 3,671 | 0.770 |
| json-1m | 9 | 5.21 | 2,738 | 3,431 | 3,423 | 0.800 |
| json-1m | 19 | 5.68 | 3,641 | 5,157 | 5,158 | 0.706 |
| json-4m | 1 | 4.24 | 3,045 | 3,870 | 3,902 | 0.786 |
| json-4m | 3 | 4.12 | 2,238 | 2,779 | 2,827 | 0.799 |
| json-4m | 9 | 4.10 | 2,024 | 2,476 | 2,488 | 0.818 |
| json-4m | 19 | 4.50 | 2,752 | 3,789 | 3,812 | 0.719 |
| json-64k | 1 | 5.49 | 2,617 | 3,576 | 3,577 | 0.730 |
| json-64k | 3 | 5.48 | 2,582 | 3,534 | 3,496 | 0.731 |
| json-64k | 9 | 5.55 | 2,479 | 3,217 | 3,186 | 0.771 |
| json-64k | 19 | 6.03 | 2,685 | 3,794 | 3,777 | 0.707 |
| mixed-1m | 1 | 3.23 | 1,473 | 1,987 | 2,015 | 0.740 |
| mixed-1m | 3 | 3.78 | 1,433 | 1,810 | 1,829 | 0.805 |
| mixed-1m | 9 | 4.11 | 1,535 | 1,971 | 1,981 | 0.788 |
| mixed-1m | 19 | 4.37 | 1,345 | 1,580 | 1,596 | 0.843 |
| mixed-4m | 1 | 3.19 | 1,399 | 1,832 | 1,856 | 0.761 |
| mixed-4m | 3 | 3.86 | 1,366 | 1,673 | 1,710 | 0.817 |
| mixed-4m | 9 | 4.26 | 1,391 | 1,763 | 1,810 | 0.802 |
| mixed-4m | 19 | 4.55 | 1,343 | 1,555 | 1,549 | 0.873 |
| mixed-64k | 1 | 2.46 | 1,314 | 1,883 | 1,876 | 0.698 |
| mixed-64k | 3 | 2.60 | 1,165 | 1,802 | 1,791 | 0.648 |
| mixed-64k | 9 | 2.78 | 1,423 | 1,734 | 1,728 | 0.821 |
| mixed-64k | 19 | 2.97 | 1,190 | 1,430 | 1,427 | 0.833 |
| src-1m | 1 | 3.37 | 1,654 | 2,011 | 2,019 | 0.825 |
| src-1m | 3 | 3.80 | 1,531 | 1,829 | 1,830 | 0.843 |
| src-1m | 9 | 4.30 | 1,643 | 2,008 | 2,014 | 0.834 |
| src-1m | 19 | 4.68 | 1,538 | 1,840 | 1,839 | 0.835 |
| src-4m | 1 | 3.52 | 1,585 | 1,925 | 1,943 | 0.828 |
| src-4m | 3 | 3.93 | 1,480 | 1,778 | 1,787 | 0.837 |
| src-4m | 9 | 4.57 | 1,615 | 1,997 | 2,004 | 0.807 |
| src-4m | 19 | 5.10 | 1,595 | 1,942 | 1,952 | 0.821 |
| src-64k | 1 | 2.92 | 1,468 | 1,795 | 1,793 | 0.817 |
| src-64k | 3 | 3.11 | 1,382 | 1,661 | 1,658 | 0.831 |
| src-64k | 9 | 3.36 | 1,358 | 1,611 | 1,601 | 0.841 |
| src-64k | 19 | 3.48 | 1,255 | 1,489 | 1,483 | 0.842 |

Median Clever / DCtx over 48 frames: 0.817 (min 0.648, max 0.958).

### Compression (MB/s of input)

At the same level, and against libzstd's lowest level whose ratio on that input is at least Clever's.

| Input | Level | Clever MB/s | Clever ratio | libzstd MB/s | libzstd ratio | Clever / libzstd speed | libzstd at >= Clever's ratio | Clever / that speed |
|---|---:|---:|---:|---:|---:|---:|---|---:|
| bin-1m | 1 | 407.9 | 3.347 | 914.0 | 3.516 | 0.447 | L1 (3.516), 925.3 MB/s | 0.441 |
| bin-1m | 3 | 302.6 | 3.752 | 693.2 | 3.882 | 0.437 | L2 (3.775), 727.9 MB/s | 0.418 |
| bin-1m | 9 | 54.3 | 4.186 | 128.8 | 4.232 | 0.421 | L8 (4.229), 132.8 MB/s | 0.407 |
| bin-1m | 19 | 16.1 | 4.228 | 8.0 | 4.744 | 2.013 | L8 (4.229), 135.2 MB/s | 0.119 |
| bin-4m | 1 | 418.3 | 3.447 | 888.8 | 3.638 | 0.470 | L1 (3.638), 893.2 MB/s | 0.468 |
| bin-4m | 3 | 333.0 | 3.897 | 666.1 | 4.076 | 0.500 | L2 (3.923), 744.0 MB/s | 0.448 |
| bin-4m | 9 | 45.8 | 4.378 | 125.7 | 4.557 | 0.365 | L6 (4.397), 196.8 MB/s | 0.231 |
| bin-4m | 19 | 6.8 | 4.554 | 6.0 | 5.144 | 1.164 | L9 (4.557), 128.2 MB/s | 0.054 |
| bin-64k | 1 | 508.2 | 2.730 | 1,093.9 | 2.898 | 0.464 | L1 (2.898), 1,094.4 MB/s | 0.465 |
| bin-64k | 3 | 388.3 | 2.933 | 947.8 | 2.988 | 0.410 | L3 (2.988), 947.3 MB/s | 0.411 |
| bin-64k | 9 | 105.8 | 3.055 | 135.6 | 3.165 | 0.778 | L5 (3.104), 350.4 MB/s | 0.302 |
| bin-64k | 19 | 62.3 | 3.059 | 8.1 | 3.526 | 7.680 | L5 (3.104), 350.2 MB/s | 0.178 |
| json-1m | 1 | 860.4 | 5.192 | 1,996.7 | 5.319 | 0.431 | L1 (5.319), 2,016.3 MB/s | 0.427 |
| json-1m | 3 | 344.3 | 5.017 | 1,011.6 | 5.051 | 0.339 | L1 (5.319), 1,969.8 MB/s | 0.175 |
| json-1m | 9 | 145.6 | 5.184 | 241.4 | 5.206 | 0.608 | L1 (5.319), 1,973.1 MB/s | 0.074 |
| json-1m | 19 | 56.5 | 5.199 | 5.6 | 5.680 | 10.072 | L1 (5.319), 1,973.6 MB/s | 0.029 |
| json-4m | 1 | 777.3 | 4.099 | 1,744.6 | 4.271 | 0.444 | L1 (4.271), 1,759.8 MB/s | 0.442 |
| json-4m | 3 | 326.4 | 4.081 | 770.5 | 4.119 | 0.424 | L1 (4.271), 1,726.2 MB/s | 0.190 |
| json-4m | 9 | 87.0 | 4.148 | 203.7 | 4.100 | 0.425 | L1 (4.271), 1,723.1 MB/s | 0.051 |
| json-4m | 19 | 34.4 | 4.093 | 6.1 | 4.498 | 5.559 | L1 (4.271), 1,724.7 MB/s | 0.020 |
| json-64k | 1 | 877.7 | 5.354 | 1,815.3 | 5.492 | 0.483 | L1 (5.492), 1,820.3 MB/s | 0.482 |
| json-64k | 3 | 543.3 | 5.428 | 1,367.0 | 5.477 | 0.398 | L1 (5.492), 1,821.8 MB/s | 0.299 |
| json-64k | 9 | 219.4 | 5.795 | 247.9 | 5.548 | 0.884 | L15 (5.948), 18.5 MB/s | 11.835 |
| json-64k | 19 | 84.2 | 5.789 | 4.3 | 6.031 | 19.862 | L15 (5.948), 18.6 MB/s | 4.521 |
| mixed-1m | 1 | 442.7 | 3.208 | 938.3 | 3.225 | 0.474 | L1 (3.225), 949.1 MB/s | 0.468 |
| mixed-1m | 3 | 286.9 | 3.572 | 594.9 | 3.799 | 0.479 | L3 (3.799), 601.8 MB/s | 0.476 |
| mixed-1m | 9 | 71.5 | 3.896 | 139.9 | 4.147 | 0.510 | L5 (3.987), 267.7 MB/s | 0.268 |
| mixed-1m | 19 | 33.1 | 3.909 | 7.5 | 4.380 | 4.413 | L5 (3.987), 267.8 MB/s | 0.124 |
| mixed-4m | 1 | 439.9 | 3.188 | 891.5 | 3.190 | 0.494 | L1 (3.190), 897.4 MB/s | 0.491 |
| mixed-4m | 3 | 323.9 | 3.628 | 546.6 | 3.901 | 0.593 | L3 (3.901), 548.3 MB/s | 0.590 |
| mixed-4m | 9 | 57.9 | 3.999 | 131.9 | 4.315 | 0.436 | L5 (4.100), 258.6 MB/s | 0.221 |
| mixed-4m | 19 | 14.9 | 4.098 | 6.8 | 4.578 | 2.159 | L5 (4.100), 262.4 MB/s | 0.057 |
| mixed-64k | 1 | 492.4 | 2.452 | 1,064.4 | 2.461 | 0.461 | L1 (2.461), 1,062.7 MB/s | 0.463 |
| mixed-64k | 3 | 347.2 | 2.586 | 812.0 | 2.596 | 0.428 | L3 (2.596), 811.8 MB/s | 0.428 |
| mixed-64k | 9 | 139.1 | 2.688 | 140.9 | 2.783 | 0.992 | L5 (2.729), 291.7 MB/s | 0.477 |
| mixed-64k | 19 | 86.7 | 2.688 | 8.3 | 2.975 | 10.420 | L5 (2.729), 293.3 MB/s | 0.295 |
| src-1m | 1 | 361.7 | 3.395 | 720.2 | 3.371 | 0.501 | L2 (3.579), 571.9 MB/s | 0.632 |
| src-1m | 3 | 288.4 | 3.773 | 519.3 | 3.805 | 0.555 | L3 (3.805), 521.5 MB/s | 0.550 |
| src-1m | 9 | 55.0 | 4.299 | 120.3 | 4.301 | 0.457 | L9 (4.301), 120.7 MB/s | 0.453 |
| src-1m | 19 | 19.0 | 4.327 | 9.0 | 4.682 | 2.102 | L10 (4.329), 95.6 MB/s | 0.199 |
| src-4m | 1 | 364.1 | 3.525 | 698.6 | 3.517 | 0.521 | L2 (3.696), 560.7 MB/s | 0.650 |
| src-4m | 3 | 305.9 | 3.887 | 484.7 | 3.927 | 0.631 | L3 (3.927), 484.3 MB/s | 0.632 |
| src-4m | 9 | 44.2 | 4.526 | 115.1 | 4.567 | 0.384 | L8 (4.547), 116.1 MB/s | 0.381 |
| src-4m | 19 | 7.9 | 4.645 | 7.3 | 5.100 | 1.094 | L11 (4.648), 64.4 MB/s | 0.123 |
| src-64k | 1 | 493.2 | 2.940 | 988.8 | 2.919 | 0.498 | L2 (2.995), 816.7 MB/s | 0.604 |
| src-64k | 3 | 386.6 | 3.105 | 786.1 | 3.111 | 0.492 | L3 (3.111), 785.6 MB/s | 0.494 |
| src-64k | 9 | 126.4 | 3.307 | 116.9 | 3.365 | 1.086 | L6 (3.314), 221.7 MB/s | 0.571 |
| src-64k | 19 | 99.4 | 3.309 | 8.6 | 3.479 | 11.554 | L6 (3.314), 221.1 MB/s | 0.450 |

### WebAssembly: `clever wasm --direct` against the LLVM route (Node/V8)

| Workload | Input | direct MB/s | LLVM MB/s | direct / LLVM time |
|---|---|---:|---:|---:|
| decompress | src-1m.3.zst | 972 | 959 | 0.985 |
| decompress | src-1m.19.zst | 1,004 | 971 | 0.959 |
| compress L1 | src-1m | 235 | 315 | 1.326 |
| compress L3 | src-1m | 201 | 245 | 1.217 |
| decompress | json-1m.3.zst | 1,859 | 2,209 | 1.183 |
| decompress | json-1m.19.zst | 2,337 | 3,016 | 1.288 |
| compress L1 | json-1m | 477 | 735 | 1.517 |
| compress L3 | json-1m | 238 | 298 | 1.254 |
| decompress | bin-1m.3.zst | 1,013 | 1,242 | 1.211 |
| decompress | bin-1m.19.zst | 944 | 1,135 | 1.196 |
| compress L1 | bin-1m | 264 | 363 | 1.359 |
| compress L3 | bin-1m | 211 | 264 | 1.251 |
| decompress | mixed-4m.3.zst | 884 | 986 | 1.110 |
| decompress | mixed-4m.19.zst | 854 | 908 | 1.058 |
| compress L1 | mixed-4m | 278 | 389 | 1.393 |
| compress L3 | mixed-4m | 219 | 279 | 1.272 |
