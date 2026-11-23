# Benchmarks

Clever's Zstandard against libzstd 1.5.7, in process, on one machine. The numbers are for
round 4: the code whose `zstd/` tree is `8825546451`. The raw log is
`bench/results/round4-2026-11-23.txt`. Rounds 1–3 are beside it (`zstd/` trees
e145757bf7, 4e54d240f2 and fd12284721), and `bench/run.sh` reproduces any of them.

**Summary.**
- **Decompression:** the decoder is round 3's (every round-4 decoder change measured
  slower and was dropped, below). libzstd is faster on 45 of 48 frames; Clever runs at
  0.67–1.03 of its speed, median 0.850 (round 3: 0.844, the same within the noise).
- **Compression, levels 1 and 3:** the entropy stage is faster, the frames byte-identical.
  Level 1 runs at 0.54–0.64 of libzstd's speed (round 3: 0.46–0.58), level 3 at 0.41–0.72
  (round 3: 0.37–0.69). libzstd stays faster at both.
- **Compression, level 9:** levels 5–12 find matches through rows of 16 instead of hash
  chains. Level 9 runs at 0.83–1.29 of libzstd's speed (round 3: 0.36–1.11), at a ratio
  0.5–1.1% below round 3's. It is faster than libzstd on the four 64 KiB inputs and at
  0.83–0.94 on the larger ones; its ratio is 1.0–7.0% below libzstd's (json-64k: 3.9%
  above).
- **Compression, level 19:** round 3's code: faster than libzstd, 4–13% worse ratio (no
  optimal parser).
- **WebAssembly:** the direct emitter takes 1.23–1.82 of the LLVM route's time (round 3:
  0.98–1.58). The decoder's sources did not change, so the decompression slowdown there
  (round 3: 0.98–1.37; now 1.33–1.82) comes from the newer compiler build.

## Round 4 against round 3

| | round 3 (`zstd/` fd12284721) | round 4 (`zstd/` 8825546451) |
|---|---:|---:|
| decompression, median over 48 frames (decoder unchanged) | 0.844 | 0.850 |
| compression level 1, same level | 0.46–0.58 | 0.54–0.64 |
| compression level 3, same level | 0.37–0.69 | 0.41–0.72 |
| compression level 9, same level | 0.36–1.11 | 0.83–1.29 |
| level 9 ratio, Clever's vs libzstd's | -7.3%–+4.5% | -7.0%–+3.9% |

Clever / libzstd per input (1m / 4m / 64k), round 3 → round 4:

| | level 1 | level 9 |
|---|---|---|
| bin | 0.50 / 0.52 / 0.50 → 0.55 / 0.58 / 0.59 | 0.41 / 0.36 / 0.80 → 0.86 / 0.83 / 1.08 |
| json | 0.46 / 0.47 / 0.50 → 0.59 / 0.62 / 0.54 | 0.57 / 0.43 / 0.90 → 0.93 / 0.88 / 1.08 |
| mixed | 0.52 / 0.55 / 0.49 → 0.60 / 0.62 / 0.55 | 0.52 / 0.44 / 1.01 → 0.94 / 0.94 / 1.17 |
| src | 0.56 / 0.58 / 0.53 → 0.61 / 0.64 / 0.62 | 0.46 / 0.39 / 1.11 → 0.91 / 0.89 / 1.29 |

**What changed** (each measured A/B against the step before it in one process, in both
link orders; two identical builds differ by about 1.5% from code placement alone).
- **Sequence bitstream** (`encodeSequences`): one flush per sequence when its extra bits
  total 23 or fewer, instead of three. Level 1 +3–4%, level 3 +1%.
- **Huffman streams** (`hufStream`): five codes per flush, written out, with workspace
  reads the fact engine proves. Level 1: JSON +10–13%, mixed +8–11%, binary +4–5%.
- **Histograms** (`hufCount`, `countCodes`): four count tables, so that a run of one byte
  or code does not wait on its own count. Level 1 +5% (JSON +10%), level 3 +3–5%.
- These three leave every frame byte-identical (all corpus inputs, levels 1–19).
- **Row-hash match finder**, levels 5–12: rows of 16 tags compared at once
  (`Vec<U8, 16>`, `maskBits`), at most 16 candidates; hash logs 19, 20 and 21 at levels
  8, 9 and 10–12. Against round 3's chains: level 9 about 2.3× faster, level 12 about
  2.4×, level 7 1.3–1.5×, level 5 1.0–1.45× (src-64k at level 5: 0.82×). The frames
  change; they decode exactly through the gate's four decoders, `zstd -t` and both wasm
  routes. Its table indices come from hashed input, so each access checks itself.

**Tried and rejected in round 4.**
- **A fast path for sequence decoding** (`decodeSeqBatch` is 63% of src-1m level 3, about
  6 ns a sequence; executing the sequences is 19%). Four versions, each slower on source:
  - the middle reload made always: 0.73× (a second dependent load on the chain);
  - the same inside the checked loop, the 31-bit branch kept: 0.81×, and trap sites came
    back;
  - a separate fast loop before the checked one: 0.75×. Clang made the repeat-offset
    choice a chain of branches there, which mispredicts;
  - that loop with the choice as masks (6 branches left in it): 0.91–0.96×.
  - The loop is bound by its dependency chain (state, table load, bit counts, reload
    load, state), not by its checks.
- **The two-symbol Huffman loop with one check per four steps** (no trap site): 1.00×,
  noise. The per-step checks are not on its critical path.
- **Unchecked hash-table access in the level-1 parser:** the index comes from the input's
  bytes, and the fact engine bounds no term derived from a load, so the accesses keep
  their checks.

## Summary tables

**Decompression** (Clever / libzstd DCtx speed; above 1 means Clever is faster):

| | level 1 | level 3 | level 9 | level 19 |
|---|---:|---:|---:|---:|
| median | 0.83 | 0.85 | 0.86 | 0.88 |
| range | 0.72–0.95 | 0.67–1.00 | 0.83–0.96 | 0.75–1.03 |

By corpus (median over its levels and sizes): bin 0.95, json 0.83, mixed 0.85, src 0.86; over all 48 frames: 0.850.

**Compression** (Clever / libzstd):

| | level 1 | level 3 | level 9 | level 19 |
|---|---:|---:|---:|---:|
| speed at the same level | 0.54–0.64 | 0.41–0.72 | 0.83–1.29 | 1.07–20.84 |
| Clever's ratio vs libzstd's, same level | -5.8%–+0.7% | -7.0%–-0.2% | -7.0%–+3.9% | -13.2%–-4.0% |
| speed against libzstd's lowest level reaching Clever's ratio | 0.54–0.80 | 0.21–0.72 | 0.11–14.40 | 0.02–4.61 |

At equal or better ratio, Clever is faster on: json-64k L9 (14.40), json-64k L19 (4.61).

**Wins, ties and losses.**
- **Wins.**
  - Level 9 at the same level on the 64 KiB inputs: bin 1.08, json 1.08, mixed 1.17, src
    1.29.
  - At equal or better ratio: json-64k at level 9 (5.763 against libzstd's 5.548), 14.4×
    faster than libzstd's level 15; its level 19 is 4.6× faster than that.
  - Level 19 compression is faster than libzstd's on every input (at a worse ratio).
  - Decompression of bin-1m and bin-4m at level 19: 1.01 and 1.03.
- **Ties.**
  - Decompression of bin-4m at level 3 (1.00).
- **Losses.**
  - Everything else, in every table below: decompression (median 0.85), levels 1 and 3,
    level 9 on the 1 and 4 MiB inputs (0.83–0.94), every ratio except json-64k's at
    level 9.
  - The direct wasm route against LLVM, on all 16 workloads.

## Round 3 against round 2 (for the record)

| | round 2 (`zstd/` 4e54d240f2) | round 3 (`zstd/` fd12284721) |
|---|---:|---:|
| decompression, median over 48 frames | 0.855 | 0.844 |
| decompression, by corpus: bin / src / mixed / json | 0.92 / 0.87 / 0.84 / 0.80 | 0.93 / 0.85 / 0.83 / 0.82 |
| decompression, best frame | 1.02 | 1.01 |
| compression level 1, same level | 0.45–0.56 | 0.46–0.58 |
| compression level 3, same level | 0.35–0.66 | 0.37–0.69 |
| compression level 9, same level (essentially unchanged code: the noise floor) | 0.34–1.05 | 0.36–1.11 |

**What changed.**
- **Huffman:** the 4-stream loops keep 8 bytes of stream ahead of each pointer in their
  conditions, so a reload has no branch.
- **Sequences:** matches of 17–32 bytes copy their second 16 bytes inline.
- **Encoder:** the fast and double-hash parsers run as instances with level 1's and level
  3's table logs as constants (`parsers_fixed.clv`, generated by `tools/gen_parsers.py`).

**Tried and rejected in round 3** (each measured against round 2, in the same process).
- **A branchless state update for the block's last sequence** (selects instead of a
  branch): src L19 0.90 → 0.68. The select sits on the FSE-state chain, where the branch
  it replaced was always predicted.
- **The two-symbol Huffman loop's steps written out with no checks.** The fact engine's
  fixed budget of 2,000 queries per function proves at most two steps per reload, and
  that version was slower on JSON (0.82 → 0.80).
- **The sequence reload's common case written out:** slightly slower (bin L9 0.90 → 0.88).
- **Removing the second literal-length check in `execSeqBatch`:** the call's result is
  opaque to the engine, so `lp + ll` then keeps a trap site.
- **Specializing the parsers through a constant-argument call to an `inline fun`:** Clever
  keeps one out-of-line body, hence the generated instances.

## Round 2 against round 1 (for the record)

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

## Setup

| | |
|---|---|
| Host | Apple M5 Max (18 cores), 48 GiB, macOS 27.3; shared with other work, so load averages are noted |
| Load | The run started after the 1-min load stayed below 6 for two minutes; it was 4.6 at the start and 7.0 at the end (other sessions' jobs between sections). The host lock (`tools/heavy.sh`) kept other heavy jobs off while each section ran |
| Clever | a copy of `../cleverlang/.lake/build/bin/clever` frozen for the round, sha256 `0fac8f23…27a4c5` (tests/unit/clever.lock records `a05edc33…c75514`, round 3's; round 3's sources give the same `dist/clever_zstd.c` with both), `CLEVER_TV=strict` |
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

`sample` (3 s at 1 kHz), the hot functions kept out of line (`noinline`) so that each
shows separately; shares of the samples.

| Workload | Profile |
|---|---|
| decompress src-1m, level 3 | `decodeSeqBatch` 63%, `execSeqBatch` 19%, Huffman 5%, the rest 13% |
| decompress bin-1m, level 1 | `decodeSeqBatch` 45%, `execSeqBatch` 22%, Huffman 18%, the rest 15% |
| compress src-1m, level 1 (round 3) | `parseFast14` 54%, `encodeSequences` 29%, `hufStream` 6%, `matchLen` 5% |
| compress json-1m, level 1 (round 3) | `parseFast14` 43%, `hufStream` 26%, histograms (`writeBlock`) 12%, `encodeSequences` 11% |
| compress src-1m, level 1 (before the histograms) | `parseFast14` 57%, `encodeSequences` 20%, `matchLen` 7%, `countCodes` 7% |
| compress json-1m, level 1 (before the histograms) | `parseFast14` 49%, `hufCount` 16%, `hufStream` 14%, `encodeSequences` 9% |

- **Decompression:** sequence decoding is the cost, and its loop is bound by the chain
  from one sequence's states to the next (two dependent loads each). Shortening that
  chain, not removing checks, is what is left.
- **Compression:** the level-1 and level-3 parsers are now most of the time. Their hash
  tables are indexed by hashed input, so every access keeps a check.

## Full results (round 4)

### Decompression (MB/s of output)

| Input | Level | Ratio | Clever | libzstd DCtx | libzstd one-shot | Clever / DCtx |
|---|---:|---:|---:|---:|---:|---:|
| bin-1m | 1 | 3.52 | 1,714 | 1,882 | 1,909 | 0.905 |
| bin-1m | 3 | 3.88 | 1,646 | 1,752 | 1,763 | 0.956 |
| bin-1m | 9 | 4.23 | 1,834 | 2,005 | 2,021 | 0.900 |
| bin-1m | 19 | 4.75 | 1,490 | 1,473 | 1,454 | 1.014 |
| bin-4m | 1 | 3.63 | 1,592 | 1,676 | 1,680 | 0.955 |
| bin-4m | 3 | 4.08 | 1,687 | 1,687 | 1,707 | 1.004 |
| bin-4m | 9 | 4.55 | 1,799 | 1,880 | 1,918 | 0.956 |
| bin-4m | 19 | 5.14 | 1,589 | 1,537 | 1,553 | 1.031 |
| bin-64k | 1 | 2.90 | 1,609 | 1,897 | 1,889 | 0.849 |
| bin-64k | 3 | 2.99 | 1,585 | 1,880 | 1,871 | 0.844 |
| bin-64k | 9 | 3.16 | 1,557 | 1,839 | 1,828 | 0.850 |
| bin-64k | 19 | 3.53 | 1,321 | 1,550 | 1,548 | 0.851 |
| json-1m | 1 | 5.32 | 3,484 | 4,282 | 4,289 | 0.817 |
| json-1m | 3 | 5.05 | 2,922 | 3,520 | 3,537 | 0.832 |
| json-1m | 9 | 5.21 | 2,865 | 3,324 | 3,333 | 0.860 |
| json-1m | 19 | 5.68 | 3,758 | 5,028 | 5,047 | 0.747 |
| json-4m | 1 | 4.24 | 3,031 | 3,681 | 3,698 | 0.830 |
| json-4m | 3 | 4.12 | 2,294 | 2,697 | 2,742 | 0.855 |
| json-4m | 9 | 4.10 | 2,115 | 2,419 | 2,440 | 0.872 |
| json-4m | 19 | 4.50 | 2,911 | 3,715 | 3,807 | 0.780 |
| json-64k | 1 | 5.49 | 2,850 | 3,546 | 3,520 | 0.804 |
| json-64k | 3 | 5.48 | 2,791 | 3,482 | 3,458 | 0.802 |
| json-64k | 9 | 5.55 | 2,687 | 3,196 | 3,179 | 0.841 |
| json-64k | 19 | 6.03 | 2,935 | 3,783 | 3,756 | 0.778 |
| mixed-1m | 1 | 3.23 | 1,529 | 1,971 | 2,005 | 0.770 |
| mixed-1m | 3 | 3.78 | 1,554 | 1,824 | 1,868 | 0.848 |
| mixed-1m | 9 | 4.11 | 1,640 | 1,971 | 2,012 | 0.828 |
| mixed-1m | 19 | 4.37 | 1,417 | 1,569 | 1,595 | 0.908 |
| mixed-4m | 1 | 3.19 | 1,471 | 1,836 | 1,842 | 0.798 |
| mixed-4m | 3 | 3.86 | 1,439 | 1,675 | 1,687 | 0.858 |
| mixed-4m | 9 | 4.26 | 1,530 | 1,806 | 1,810 | 0.844 |
| mixed-4m | 19 | 4.55 | 1,424 | 1,540 | 1,539 | 0.926 |
| mixed-64k | 1 | 2.46 | 1,340 | 1,855 | 1,852 | 0.721 |
| mixed-64k | 3 | 2.60 | 1,185 | 1,780 | 1,772 | 0.665 |
| mixed-64k | 9 | 2.78 | 1,504 | 1,718 | 1,712 | 0.875 |
| mixed-64k | 19 | 2.97 | 1,254 | 1,415 | 1,411 | 0.885 |
| src-1m | 1 | 3.37 | 1,713 | 1,980 | 1,982 | 0.866 |
| src-1m | 3 | 3.80 | 1,601 | 1,809 | 1,811 | 0.882 |
| src-1m | 9 | 4.30 | 1,711 | 1,985 | 1,988 | 0.864 |
| src-1m | 19 | 4.68 | 1,603 | 1,817 | 1,816 | 0.881 |
| src-4m | 1 | 3.52 | 1,567 | 1,802 | 1,742 | 0.863 |
| src-4m | 3 | 3.93 | 1,476 | 1,630 | 1,627 | 0.892 |
| src-4m | 9 | 4.57 | 1,368 | 1,656 | 1,639 | 0.842 |
| src-4m | 19 | 5.10 | 1,291 | 1,549 | 1,551 | 0.831 |
| src-64k | 1 | 2.92 | 1,222 | 1,563 | 1,561 | 0.782 |
| src-64k | 3 | 3.11 | 1,174 | 1,432 | 1,428 | 0.821 |
| src-64k | 9 | 3.36 | 1,160 | 1,397 | 1,396 | 0.831 |
| src-64k | 19 | 3.48 | 1,053 | 1,262 | 1,281 | 0.847 |

Median Clever / DCtx over 48 frames: 0.850 (min 0.665, max 1.031).

### Compression (MB/s of input)

At the same level, and against libzstd's lowest level whose ratio on that input is at least Clever's.

| Input | Level | Clever MB/s | Clever ratio | libzstd MB/s | libzstd ratio | Clever / libzstd speed | libzstd at >= Clever's ratio | Clever / that speed |
|---|---:|---:|---:|---:|---:|---:|---|---:|
| bin-1m | 1 | 386.2 | 3.347 | 695.5 | 3.516 | 0.551 | L1 (3.516), 706.2 MB/s | 0.548 |
| bin-1m | 3 | 269.5 | 3.752 | 527.0 | 3.882 | 0.508 | L2 (3.775), 573.4 MB/s | 0.468 |
| bin-1m | 9 | 77.2 | 4.140 | 91.2 | 4.232 | 0.861 | L6 (4.148), 145.5 MB/s | 0.537 |
| bin-1m | 19 | 14.2 | 4.228 | 7.0 | 4.744 | 1.931 | L8 (4.229), 123.7 MB/s | 0.109 |
| bin-4m | 1 | 515.0 | 3.447 | 886.3 | 3.638 | 0.579 | L1 (3.638), 887.8 MB/s | 0.579 |
| bin-4m | 3 | 396.4 | 3.897 | 675.0 | 4.076 | 0.588 | L2 (3.923), 749.7 MB/s | 0.530 |
| bin-4m | 9 | 108.0 | 4.411 | 130.3 | 4.557 | 0.826 | L7 (4.446), 175.1 MB/s | 0.618 |
| bin-4m | 19 | 7.6 | 4.554 | 6.3 | 5.144 | 1.196 | L9 (4.557), 132.7 MB/s | 0.057 |
| bin-64k | 1 | 641.9 | 2.730 | 1,093.9 | 2.898 | 0.587 | L1 (2.898), 1,094.4 MB/s | 0.587 |
| bin-64k | 3 | 465.2 | 2.933 | 949.1 | 2.988 | 0.489 | L3 (2.988), 950.6 MB/s | 0.487 |
| bin-64k | 9 | 148.5 | 3.048 | 136.8 | 3.165 | 1.080 | L5 (3.104), 351.9 MB/s | 0.422 |
| bin-64k | 19 | 64.5 | 3.059 | 8.1 | 3.526 | 7.943 | L5 (3.104), 352.1 MB/s | 0.183 |
| json-1m | 1 | 1,168.7 | 5.192 | 1,996.2 | 5.319 | 0.587 | L1 (5.319), 2,021.2 MB/s | 0.576 |
| json-1m | 3 | 406.6 | 5.017 | 1,004.9 | 5.051 | 0.405 | L1 (5.319), 1,972.5 MB/s | 0.207 |
| json-1m | 9 | 228.2 | 5.153 | 244.4 | 5.206 | 0.934 | L1 (5.319), 1,960.6 MB/s | 0.116 |
| json-1m | 19 | 56.8 | 5.199 | 5.4 | 5.680 | 10.906 | L1 (5.319), 1,977.9 MB/s | 0.029 |
| json-4m | 1 | 1,090.2 | 4.099 | 1,758.0 | 4.271 | 0.620 | L1 (4.271), 1,763.2 MB/s | 0.619 |
| json-4m | 3 | 399.9 | 4.081 | 772.7 | 4.119 | 0.518 | L1 (4.271), 1,748.8 MB/s | 0.229 |
| json-4m | 9 | 186.2 | 4.070 | 211.6 | 4.100 | 0.883 | L1 (4.271), 1,740.1 MB/s | 0.107 |
| json-4m | 19 | 33.8 | 4.093 | 5.8 | 4.498 | 5.618 | L1 (4.271), 1,711.3 MB/s | 0.019 |
| json-64k | 1 | 984.5 | 5.354 | 1,817.2 | 5.492 | 0.542 | L1 (5.492), 1,821.1 MB/s | 0.542 |
| json-64k | 3 | 611.2 | 5.428 | 1,328.3 | 5.477 | 0.460 | L1 (5.492), 1,815.1 MB/s | 0.337 |
| json-64k | 9 | 263.5 | 5.763 | 244.7 | 5.548 | 1.079 | L15 (5.948), 18.1 MB/s | 14.400 |
| json-64k | 19 | 84.0 | 5.789 | 4.0 | 6.031 | 20.843 | L15 (5.948), 18.1 MB/s | 4.609 |
| mixed-1m | 1 | 551.9 | 3.208 | 921.0 | 3.225 | 0.599 | L1 (3.225), 937.7 MB/s | 0.588 |
| mixed-1m | 3 | 325.2 | 3.572 | 585.2 | 3.799 | 0.556 | L3 (3.799), 587.0 MB/s | 0.555 |
| mixed-1m | 9 | 125.2 | 3.871 | 131.3 | 4.147 | 0.940 | L5 (3.987), 257.6 MB/s | 0.480 |
| mixed-1m | 19 | 32.1 | 3.909 | 7.1 | 4.380 | 4.511 | L5 (3.987), 265.6 MB/s | 0.122 |
| mixed-4m | 1 | 542.1 | 3.188 | 873.9 | 3.190 | 0.621 | L1 (3.190), 876.6 MB/s | 0.621 |
| mixed-4m | 3 | 372.4 | 3.628 | 531.1 | 3.901 | 0.700 | L3 (3.901), 537.1 MB/s | 0.698 |
| mixed-4m | 9 | 119.3 | 4.012 | 125.4 | 4.315 | 0.936 | L5 (4.100), 249.7 MB/s | 0.473 |
| mixed-4m | 19 | 13.3 | 4.098 | 6.3 | 4.578 | 2.150 | L5 (4.100), 257.8 MB/s | 0.052 |
| mixed-64k | 1 | 583.2 | 2.452 | 1,057.9 | 2.461 | 0.551 | L1 (2.461), 1,057.7 MB/s | 0.551 |
| mixed-64k | 3 | 400.7 | 2.586 | 806.1 | 2.596 | 0.496 | L3 (2.596), 807.0 MB/s | 0.494 |
| mixed-64k | 9 | 163.7 | 2.685 | 139.8 | 2.783 | 1.173 | L5 (2.729), 290.9 MB/s | 0.562 |
| mixed-64k | 19 | 86.5 | 2.688 | 7.8 | 2.975 | 10.940 | L5 (2.729), 285.0 MB/s | 0.304 |
| src-1m | 1 | 443.4 | 3.395 | 711.5 | 3.371 | 0.613 | L2 (3.579), 555.1 MB/s | 0.781 |
| src-1m | 3 | 298.6 | 3.773 | 482.2 | 3.805 | 0.661 | L3 (3.805), 492.7 MB/s | 0.644 |
| src-1m | 9 | 103.6 | 4.253 | 113.7 | 4.301 | 0.910 | L8 (4.299), 116.1 MB/s | 0.894 |
| src-1m | 19 | 17.2 | 4.327 | 7.9 | 4.682 | 2.178 | L10 (4.329), 89.8 MB/s | 0.192 |
| src-4m | 1 | 434.1 | 3.525 | 678.7 | 3.517 | 0.639 | L2 (3.696), 543.3 MB/s | 0.797 |
| src-4m | 3 | 341.7 | 3.887 | 474.6 | 3.927 | 0.718 | L3 (3.927), 473.7 MB/s | 0.721 |
| src-4m | 9 | 98.2 | 4.485 | 110.3 | 4.567 | 0.890 | L8 (4.547), 112.7 MB/s | 0.874 |
| src-4m | 19 | 6.7 | 4.645 | 6.1 | 5.100 | 1.069 | L11 (4.648), 61.2 MB/s | 0.110 |
| src-64k | 1 | 609.0 | 2.940 | 982.0 | 2.919 | 0.621 | L2 (2.995), 802.4 MB/s | 0.760 |
| src-64k | 3 | 445.6 | 3.105 | 775.1 | 3.111 | 0.574 | L3 (3.111), 777.4 MB/s | 0.573 |
| src-64k | 9 | 145.5 | 3.297 | 114.4 | 3.365 | 1.293 | L6 (3.314), 215.5 MB/s | 0.686 |
| src-64k | 19 | 101.7 | 3.309 | 8.3 | 3.479 | 12.163 | L6 (3.314), 218.5 MB/s | 0.467 |

### WebAssembly: `clever wasm --direct` against the LLVM route (Node/V8)

| Workload | Input | direct MB/s | LLVM MB/s | direct / LLVM time |
|---|---|---:|---:|---:|
| decompress | src-1m.3.zst | 717 | 972 | 1.356 |
| decompress | src-1m.19.zst | 733 | 983 | 1.334 |
| compress L1 | src-1m | 264 | 340 | 1.284 |
| compress L3 | src-1m | 221 | 271 | 1.227 |
| decompress | json-1m.3.zst | 1,346 | 2,225 | 1.648 |
| decompress | json-1m.19.zst | 1,697 | 3,098 | 1.819 |
| compress L1 | json-1m | 589 | 906 | 1.531 |
| compress L3 | json-1m | 273 | 346 | 1.276 |
| decompress | bin-1m.3.zst | 765 | 1,269 | 1.661 |
| decompress | bin-1m.19.zst | 705 | 1,169 | 1.648 |
| compress L1 | bin-1m | 296 | 397 | 1.337 |
| compress L3 | bin-1m | 223 | 277 | 1.243 |
| decompress | mixed-4m.3.zst | 590 | 854 | 1.384 |
| decompress | mixed-4m.19.zst | 634 | 880 | 1.391 |
| compress L1 | mixed-4m | 316 | 415 | 1.349 |
| compress L3 | mixed-4m | 193 | 266 | 1.345 |
