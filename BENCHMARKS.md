# Benchmarks

Clever's Zstandard against libzstd 1.5.7, in process, on one machine. The numbers are for
round 4: the code whose `zstd/` tree is `5b2890547f`. The raw log is
`bench/results/round4-2026-11-23.txt`. Rounds 1–3 are beside it (`zstd/` trees
e145757bf7, 4e54d240f2 and fd12284721), and `bench/run.sh` reproduces any of them.

**Summary.**
- **Decompression:** the decoder is round 3's (every round-4 decoder change measured
  slower or level and was dropped, below). libzstd is faster on 47 of 48 frames; Clever
  runs at 0.66–1.02 of its speed, median 0.855 (round 3: 0.844, the same within the noise).
- **Compression, levels 1 and 3:** the entropy stage is faster, the frames byte-identical.
  Level 1 runs at 0.53–0.64 of libzstd's speed (round 3: 0.46–0.58), level 3 at 0.41–0.72
  (round 3: 0.37–0.69). libzstd stays faster at both.
- **Compression, level 9:** levels 5–12 find matches through rows of 16 instead of hash
  chains. Level 9 runs at 0.82–1.32 of libzstd's speed (round 3: 0.36–1.11); its ratio
  moved by -1.9% to +0.8% from round 3's. It is faster than libzstd on the four 64 KiB
  inputs and at 0.82–0.96 on the larger ones; its ratio is 0.7–7.0% below libzstd's
  (json-64k: 3.9% above).
- **Compression, level 19:** round 3's code: faster than libzstd on 11 of 12 inputs, 4–13%
  worse ratio (no optimal parser). src-4m measured 0.89 (round 3: 1.06); the code did not
  change, and why the run differs was not established.
- **WebAssembly:** the direct emitter takes 0.99–1.54 of the LLVM route's time (round 3:
  0.98–1.58).

## Round 4 against round 3

| | round 3 (`zstd/` fd12284721) | round 4 (`zstd/` 5b2890547f) |
|---|---:|---:|
| decompression, median over 48 frames (decoder unchanged) | 0.844 | 0.855 |
| compression level 1, same level | 0.46–0.58 | 0.53–0.64 |
| compression level 3, same level | 0.37–0.69 | 0.41–0.72 |
| compression level 9, same level | 0.36–1.11 | 0.82–1.32 |
| level 9 ratio, Clever's vs libzstd's | -7.3%–+4.5% | -7.0%–+3.9% |

Clever / libzstd per input (1m / 4m / 64k), round 3 → round 4, each from its own run:

| | level 1 | level 9 |
|---|---|---|
| bin | 0.50 / 0.52 / 0.50 → 0.56 / 0.58 / 0.58 | 0.41 / 0.36 / 0.80 → 0.84 / 0.82 / 1.08 |
| json | 0.46 / 0.47 / 0.50 → 0.58 / 0.62 / 0.53 | 0.57 / 0.43 / 0.90 → 0.87 / 0.86 / 1.05 |
| mixed | 0.52 / 0.55 / 0.49 → 0.60 / 0.62 / 0.53 | 0.52 / 0.44 / 1.01 → 0.94 / 0.92 / 1.18 |
| src | 0.56 / 0.58 / 0.53 → 0.62 / 0.64 / 0.61 | 0.46 / 0.39 / 1.11 → 0.96 / 0.91 / 1.32 |

Level 9 ratio, round 3 → round 4: bin -1.1% / +0.8% / -0.2%, json -0.6% / -1.9% / -0.6%,
mixed -0.6% / +0.3% / -0.1%, src -1.1% / -0.9% / -0.3%.

**What changed** (each measured A/B against the step before it in one process, in both
link orders; two identical builds differ by about 1.5% from code placement alone).
- **Sequence bitstream** (`encodeSequences`): one flush per sequence when its extra bits
  total 23 or fewer, instead of three. Level 1 +3–4%, level 3 +1%.
- **Huffman streams** (`hufStream`): five codes per flush, written out, with workspace
  reads the fact engine proves. Level 1: JSON +10–13%, mixed +8–11%, binary +4–5%.
- **Histograms** (`hufCount`, `countCodes`): four count tables, so that a run of one byte
  or code does not wait on its own count. Level 1 +5% (JSON +10%), level 3 +3–5%.
- These three leave every frame byte-identical (all corpus inputs, levels 1–19).
- **Row-hash match finder**, levels 5–12: rows of 16 tags, compared as two words (an
  exact zero-byte test), at most 16 candidates; hash logs 19, 20 and 21 at levels 8, 9
  and 10–12. The frames change; they decode exactly through the gate's four decoders,
  `zstd -t` and both wasm routes.
  - Measured in the benchmark: level 9 only (the table above).
  - Levels 5, 7 and 12 were measured once against round 3's chains, 7 rounds, 1 MiB
    inputs, before the final hash logs (level 12 still at hash log 19): level 5 1.0–1.45×,
    level 7 1.3–1.55×, level 12 2.0–2.9× (1.5× libzstd's speed there); src-64k at level 5
    0.82×. Levels 6, 8 and 10–12 at their final settings are not benchmarked.
  - A first version compared the tags as a `Vec<U8, 16>` (`maskBits`). With it in the
    module, the direct wasm route decoded 1.24–1.39× slower than round 3's module (same
    Node process; found by building each commit). The compiler gives round 3's sources
    their committed wasm byte for byte, so the cause was that compare, and the two-word
    version restored the speed (0.99–1.03 of round 3's) with identical frames.

**Tried and rejected in round 4.**
- **A fast path for sequence decoding** (`decodeSeqBatch` is 63% of src-1m level 3, about
  6 ns a sequence; executing the sequences is 19%). Four versions, each slower on source:
  - the middle reload made always: 0.73×;
  - the same inside the checked loop, the 31-bit branch kept: 0.81×, and trap sites came
    back;
  - a separate fast loop before the checked one: 0.75×. In its assembly clang made the
    repeat-offset choice a chain of branches;
  - that loop with the choice as masks (6 branches left in it): 0.91–0.96×.
  - The last two were measured at a load of 30–45 (other sessions' jobs), both orders
    agreeing. A second dependent load per sequence, and those branches mispredicting,
    are plausible causes, not established ones.
- **Shift counts stored in the FSE entries** (63 - bits as an entry field, so a read's
  shift is that field): 0.99–1.01×, noise.
- **The two-symbol Huffman loop with one check per four steps** (no trap site): 1.00×,
  noise.
- **Unchecked hash-table access in the level-1 parser:** the index comes from the input's
  bytes, and the fact engine bounds no term derived from a load, so the accesses keep
  their checks.

## Summary tables

**Decompression** (Clever / libzstd DCtx speed; above 1 means Clever is faster):

| | level 1 | level 3 | level 9 | level 19 |
|---|---:|---:|---:|---:|
| median | 0.84 | 0.85 | 0.86 | 0.88 |
| range | 0.72–0.94 | 0.66–0.97 | 0.82–0.94 | 0.75–1.02 |

By corpus (median over its levels and sizes): bin 0.94, json 0.82, mixed 0.85, src 0.87; over all 48 frames: 0.855.

**Compression** (Clever / libzstd):

| | level 1 | level 3 | level 9 | level 19 |
|---|---:|---:|---:|---:|
| speed at the same level | 0.53–0.64 | 0.41–0.72 | 0.82–1.32 | 0.89–20.59 |
| Clever's ratio vs libzstd's, same level | -5.8%–+0.7% | -7.0%–-0.2% | -7.0%–+3.9% | -13.2%–-4.0% |
| speed against libzstd's lowest level reaching Clever's ratio | 0.53–0.81 | 0.21–0.72 | 0.10–14.07 | 0.02–4.66 |

At equal or better ratio, Clever is faster on: json-64k L9 (14.07), json-64k L19 (4.66).

**Wins, ties and losses.**
- **Wins.**
  - Level 9 at the same level on the 64 KiB inputs: bin 1.08, json 1.05, mixed 1.18, src
    1.32.
  - At equal or better ratio: json-64k at level 9 (5.763 against libzstd's 5.548), 14.1×
    faster than libzstd's level 15; its level 19 is 4.7× faster than that.
  - Level 19 compression is faster than libzstd's on 11 of 12 inputs (at a worse ratio).
- **Ties.**
  - Decompression of bin-4m at level 19 (1.02).
  - Level-19 source decompression on the direct wasm route (0.99 of LLVM's time).
- **Losses.**
  - Everything else, in every table below: decompression (median 0.855), levels 1 and 3,
    level 9 on the 1 and 4 MiB inputs (0.82–0.96), every ratio except json-64k's at
    level 9, and the direct wasm route on 15 of 16 workloads.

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
| Load | The run started after the 1-min load stayed below 6 for two minutes; it was 6.6 at the start (the 1-min average lags) and 1.7 at the end; other sessions' jobs ran between sections. The host lock (`tools/heavy.sh`) kept other heavy jobs off while each section ran |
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

- **Decompression:** sequence decoding is the cost. One plausible reading (not
  established): its loop is bound by the chain from one sequence's states to the next,
  two dependent loads each, rather than by its checks; removing checks measured nothing.
- **Compression:** the level-1 and level-3 parsers are now most of the time. Their hash
  tables are indexed by hashed input, so every access keeps a check.

## Full results (round 4)

### Decompression (MB/s of output)

| Input | Level | Ratio | Clever | libzstd DCtx | libzstd one-shot | Clever / DCtx |
|---|---:|---:|---:|---:|---:|---:|
| bin-1m | 1 | 3.52 | 1,712 | 1,874 | 1,889 | 0.915 |
| bin-1m | 3 | 3.88 | 1,698 | 1,812 | 1,785 | 0.937 |
| bin-1m | 9 | 4.23 | 1,822 | 2,032 | 1,993 | 0.895 |
| bin-1m | 19 | 4.75 | 1,583 | 1,612 | 1,619 | 0.983 |
| bin-4m | 1 | 3.63 | 1,638 | 1,742 | 1,737 | 0.939 |
| bin-4m | 3 | 4.08 | 1,629 | 1,698 | 1,688 | 0.967 |
| bin-4m | 9 | 4.55 | 1,765 | 1,901 | 1,910 | 0.937 |
| bin-4m | 19 | 5.14 | 1,585 | 1,559 | 1,567 | 1.020 |
| bin-64k | 1 | 2.90 | 1,619 | 1,903 | 1,899 | 0.850 |
| bin-64k | 3 | 2.99 | 1,593 | 1,882 | 1,877 | 0.846 |
| bin-64k | 9 | 3.16 | 1,567 | 1,846 | 1,837 | 0.849 |
| bin-64k | 19 | 3.53 | 1,320 | 1,559 | 1,551 | 0.849 |
| json-1m | 1 | 5.32 | 3,502 | 4,305 | 4,300 | 0.813 |
| json-1m | 3 | 5.05 | 2,921 | 3,518 | 3,509 | 0.826 |
| json-1m | 9 | 5.21 | 2,875 | 3,328 | 3,344 | 0.861 |
| json-1m | 19 | 5.68 | 3,784 | 5,048 | 5,076 | 0.748 |
| json-4m | 1 | 4.24 | 3,097 | 3,750 | 3,757 | 0.825 |
| json-4m | 3 | 4.12 | 2,328 | 2,739 | 2,758 | 0.854 |
| json-4m | 9 | 4.10 | 2,142 | 2,452 | 2,466 | 0.881 |
| json-4m | 19 | 4.50 | 2,938 | 3,811 | 3,926 | 0.762 |
| json-64k | 1 | 5.49 | 2,879 | 3,581 | 3,571 | 0.804 |
| json-64k | 3 | 5.48 | 2,816 | 3,521 | 3,517 | 0.799 |
| json-64k | 9 | 5.55 | 2,711 | 3,230 | 3,225 | 0.840 |
| json-64k | 19 | 6.03 | 2,955 | 3,818 | 3,809 | 0.774 |
| mixed-1m | 1 | 3.23 | 1,554 | 2,025 | 2,043 | 0.774 |
| mixed-1m | 3 | 3.78 | 1,559 | 1,848 | 1,863 | 0.850 |
| mixed-1m | 9 | 4.11 | 1,651 | 2,017 | 2,041 | 0.820 |
| mixed-1m | 19 | 4.37 | 1,428 | 1,591 | 1,625 | 0.897 |
| mixed-4m | 1 | 3.19 | 1,478 | 1,854 | 1,863 | 0.799 |
| mixed-4m | 3 | 3.86 | 1,439 | 1,674 | 1,682 | 0.855 |
| mixed-4m | 9 | 4.26 | 1,543 | 1,814 | 1,823 | 0.851 |
| mixed-4m | 19 | 4.55 | 1,427 | 1,542 | 1,551 | 0.921 |
| mixed-64k | 1 | 2.46 | 1,347 | 1,870 | 1,862 | 0.720 |
| mixed-64k | 3 | 2.60 | 1,189 | 1,792 | 1,786 | 0.663 |
| mixed-64k | 9 | 2.78 | 1,506 | 1,715 | 1,708 | 0.878 |
| mixed-64k | 19 | 2.97 | 1,251 | 1,412 | 1,409 | 0.885 |
| src-1m | 1 | 3.37 | 1,701 | 1,981 | 1,980 | 0.859 |
| src-1m | 3 | 3.80 | 1,594 | 1,820 | 1,824 | 0.874 |
| src-1m | 9 | 4.30 | 1,708 | 2,005 | 2,009 | 0.853 |
| src-1m | 19 | 4.68 | 1,598 | 1,843 | 1,847 | 0.871 |
| src-4m | 1 | 3.52 | 1,666 | 1,924 | 1,946 | 0.871 |
| src-4m | 3 | 3.93 | 1,577 | 1,793 | 1,802 | 0.884 |
| src-4m | 9 | 4.57 | 1,707 | 2,011 | 2,032 | 0.853 |
| src-4m | 19 | 5.10 | 1,668 | 1,934 | 1,959 | 0.866 |
| src-64k | 1 | 2.92 | 1,519 | 1,810 | 1,804 | 0.840 |
| src-64k | 3 | 3.11 | 1,463 | 1,672 | 1,668 | 0.874 |
| src-64k | 9 | 3.36 | 1,437 | 1,626 | 1,625 | 0.883 |
| src-64k | 19 | 3.48 | 1,330 | 1,505 | 1,502 | 0.882 |

Median Clever / DCtx over 48 frames: 0.855 (min 0.663, max 1.020).

### Compression (MB/s of input)

At the same level, and against libzstd's lowest level whose ratio on that input is at least Clever's.

| Input | Level | Clever MB/s | Clever ratio | libzstd MB/s | libzstd ratio | Clever / libzstd speed | libzstd at >= Clever's ratio | Clever / that speed |
|---|---:|---:|---:|---:|---:|---:|---|---:|
| bin-1m | 1 | 519.5 | 3.347 | 936.5 | 3.516 | 0.555 | L1 (3.516), 939.2 MB/s | 0.551 |
| bin-1m | 3 | 365.2 | 3.752 | 711.1 | 3.882 | 0.511 | L2 (3.775), 744.7 MB/s | 0.488 |
| bin-1m | 9 | 111.8 | 4.140 | 133.9 | 4.232 | 0.840 | L6 (4.148), 204.6 MB/s | 0.548 |
| bin-1m | 19 | 15.4 | 4.228 | 7.9 | 4.744 | 1.976 | L8 (4.229), 136.5 MB/s | 0.113 |
| bin-4m | 1 | 521.1 | 3.447 | 893.7 | 3.638 | 0.581 | L1 (3.638), 891.0 MB/s | 0.583 |
| bin-4m | 3 | 401.7 | 3.897 | 681.8 | 4.076 | 0.587 | L2 (3.923), 757.6 MB/s | 0.527 |
| bin-4m | 9 | 109.5 | 4.411 | 133.9 | 4.557 | 0.822 | L7 (4.446), 177.6 MB/s | 0.619 |
| bin-4m | 19 | 8.8 | 4.554 | 6.9 | 5.144 | 1.277 | L9 (4.557), 136.8 MB/s | 0.064 |
| bin-64k | 1 | 635.8 | 2.730 | 1,108.1 | 2.898 | 0.575 | L1 (2.898), 1,108.6 MB/s | 0.575 |
| bin-64k | 3 | 472.4 | 2.933 | 958.8 | 2.988 | 0.493 | L3 (2.988), 959.1 MB/s | 0.492 |
| bin-64k | 9 | 148.8 | 3.048 | 138.5 | 3.165 | 1.075 | L5 (3.104), 352.7 MB/s | 0.420 |
| bin-64k | 19 | 64.7 | 3.059 | 8.2 | 3.526 | 7.855 | L5 (3.104), 353.7 MB/s | 0.183 |
| json-1m | 1 | 1,165.8 | 5.192 | 2,005.5 | 5.319 | 0.582 | L1 (5.319), 2,029.0 MB/s | 0.577 |
| json-1m | 3 | 410.5 | 5.017 | 1,012.2 | 5.051 | 0.405 | L1 (5.319), 1,969.6 MB/s | 0.208 |
| json-1m | 9 | 223.8 | 5.153 | 255.4 | 5.206 | 0.873 | L1 (5.319), 1,986.0 MB/s | 0.112 |
| json-1m | 19 | 58.0 | 5.199 | 5.6 | 5.680 | 10.306 | L1 (5.319), 1,988.3 MB/s | 0.029 |
| json-4m | 1 | 1,094.6 | 4.099 | 1,762.0 | 4.271 | 0.623 | L1 (4.271), 1,781.5 MB/s | 0.618 |
| json-4m | 3 | 398.4 | 4.081 | 779.0 | 4.119 | 0.518 | L1 (4.271), 1,742.4 MB/s | 0.229 |
| json-4m | 9 | 180.9 | 4.070 | 211.0 | 4.100 | 0.859 | L1 (4.271), 1,733.4 MB/s | 0.104 |
| json-4m | 19 | 34.1 | 4.093 | 5.5 | 4.498 | 5.556 | L1 (4.271), 1,677.4 MB/s | 0.020 |
| json-64k | 1 | 946.7 | 5.354 | 1,789.1 | 5.492 | 0.527 | L1 (5.492), 1,779.3 MB/s | 0.538 |
| json-64k | 3 | 611.9 | 5.428 | 1,328.2 | 5.477 | 0.461 | L1 (5.492), 1,808.3 MB/s | 0.338 |
| json-64k | 9 | 256.0 | 5.763 | 245.1 | 5.548 | 1.048 | L15 (5.948), 18.2 MB/s | 14.067 |
| json-64k | 19 | 85.5 | 5.789 | 4.2 | 6.031 | 20.589 | L15 (5.948), 18.4 MB/s | 4.659 |
| mixed-1m | 1 | 560.0 | 3.208 | 937.0 | 3.225 | 0.597 | L1 (3.225), 974.6 MB/s | 0.575 |
| mixed-1m | 3 | 331.3 | 3.572 | 590.9 | 3.799 | 0.563 | L3 (3.799), 603.8 MB/s | 0.552 |
| mixed-1m | 9 | 128.0 | 3.871 | 135.6 | 4.147 | 0.939 | L5 (3.987), 265.3 MB/s | 0.480 |
| mixed-1m | 19 | 30.6 | 3.909 | 6.9 | 4.380 | 4.453 | L5 (3.987), 261.5 MB/s | 0.117 |
| mixed-4m | 1 | 554.2 | 3.188 | 892.7 | 3.190 | 0.620 | L1 (3.190), 895.2 MB/s | 0.618 |
| mixed-4m | 3 | 384.2 | 3.628 | 547.5 | 3.901 | 0.700 | L3 (3.901), 551.9 MB/s | 0.695 |
| mixed-4m | 9 | 122.4 | 4.012 | 133.1 | 4.315 | 0.916 | L5 (4.100), 261.4 MB/s | 0.470 |
| mixed-4m | 19 | 14.2 | 4.098 | 6.4 | 4.578 | 2.163 | L5 (4.100), 255.4 MB/s | 0.055 |
| mixed-64k | 1 | 557.6 | 2.452 | 1,035.1 | 2.461 | 0.529 | L1 (2.461), 1,026.2 MB/s | 0.534 |
| mixed-64k | 3 | 381.0 | 2.586 | 785.0 | 2.596 | 0.494 | L3 (2.596), 782.3 MB/s | 0.489 |
| mixed-64k | 9 | 154.2 | 2.685 | 128.6 | 2.783 | 1.175 | L5 (2.729), 275.8 MB/s | 0.556 |
| mixed-64k | 19 | 83.2 | 2.688 | 7.8 | 2.975 | 10.653 | L5 (2.729), 283.5 MB/s | 0.292 |
| src-1m | 1 | 429.5 | 3.395 | 690.7 | 3.371 | 0.615 | L2 (3.579), 547.1 MB/s | 0.780 |
| src-1m | 3 | 314.5 | 3.773 | 488.1 | 3.805 | 0.645 | L3 (3.805), 491.4 MB/s | 0.642 |
| src-1m | 9 | 98.1 | 4.253 | 103.4 | 4.301 | 0.955 | L8 (4.299), 107.8 MB/s | 0.911 |
| src-1m | 19 | 14.2 | 4.327 | 6.2 | 4.682 | 2.292 | L10 (4.329), 83.4 MB/s | 0.171 |
| src-4m | 1 | 425.5 | 3.525 | 666.0 | 3.517 | 0.639 | L2 (3.696), 527.5 MB/s | 0.805 |
| src-4m | 3 | 327.8 | 3.887 | 454.2 | 3.927 | 0.721 | L3 (3.927), 456.4 MB/s | 0.720 |
| src-4m | 9 | 86.7 | 4.485 | 96.5 | 4.567 | 0.907 | L8 (4.547), 101.7 MB/s | 0.851 |
| src-4m | 19 | 5.5 | 4.645 | 5.1 | 5.100 | 0.888 | L11 (4.648), 58.2 MB/s | 0.092 |
| src-64k | 1 | 598.2 | 2.940 | 979.1 | 2.919 | 0.605 | L2 (2.995), 801.2 MB/s | 0.747 |
| src-64k | 3 | 445.2 | 3.105 | 777.2 | 3.111 | 0.575 | L3 (3.111), 775.4 MB/s | 0.572 |
| src-64k | 9 | 152.7 | 3.297 | 115.9 | 3.365 | 1.318 | L6 (3.314), 214.6 MB/s | 0.712 |
| src-64k | 19 | 98.6 | 3.309 | 8.4 | 3.479 | 11.725 | L6 (3.314), 222.5 MB/s | 0.442 |

### WebAssembly: `clever wasm --direct` against the LLVM route (Node/V8)

| Workload | Input | direct MB/s | LLVM MB/s | direct / LLVM time |
|---|---|---:|---:|---:|
| decompress | src-1m.3.zst | 1,005 | 1,031 | 1.024 |
| decompress | src-1m.19.zst | 1,035 | 1,032 | 0.992 |
| compress L1 | src-1m | 283 | 350 | 1.226 |
| compress L3 | src-1m | 238 | 282 | 1.190 |
| decompress | json-1m.3.zst | 1,870 | 2,255 | 1.209 |
| decompress | json-1m.19.zst | 2,317 | 3,189 | 1.374 |
| compress L1 | json-1m | 613 | 938 | 1.541 |
| compress L3 | json-1m | 285 | 357 | 1.260 |
| decompress | bin-1m.3.zst | 1,044 | 1,328 | 1.267 |
| decompress | bin-1m.19.zst | 962 | 1,207 | 1.252 |
| compress L1 | bin-1m | 317 | 410 | 1.291 |
| compress L3 | bin-1m | 250 | 311 | 1.244 |
| decompress | mixed-4m.3.zst | 902 | 1,025 | 1.140 |
| decompress | mixed-4m.19.zst | 878 | 942 | 1.089 |
| compress L1 | mixed-4m | 340 | 450 | 1.335 |
| compress L3 | mixed-4m | 262 | 328 | 1.252 |
