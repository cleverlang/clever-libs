# Benchmarks

Clever's Zstandard against libzstd 1.5.7, in process, on one machine. The numbers are for
round 6: the code whose `zstd/` tree is `5470dff0e7`. The raw log is
`bench/results/round6-2026-11-25.txt`, and the paired round-5-vs-round-6 log is
`bench/results/round6-paired-2026-11-25.txt`. Rounds 1–5 are beside them (`zstd/` trees
e145757bf7, 4e54d240f2, fd12284721, 5b2890547f and f90fedb604), and `bench/run.sh`
reproduces any of them.

**Summary.**
- **Decompression:** Clever now beats libzstd DCtx on the median frame: **18 wins, 17 ties,
  13 losses** (round 5: 3 / 1 / 44; a win is above 1.02, a tie 0.98–1.02, a loss below
  0.98). Clever runs at 0.879–1.306 of libzstd's speed, median **1.003** (`bench/report.py`
  upper middle of 48; even midpoint 1.000, geometric mean 1.017; round 5: median 0.896).
  Top wins: bin-4m L19 1.306, bin-1m L19 1.233, bin-4m L3 1.216, bin-4m L9 1.173,
  bin-4m L1 1.152, bin-1m L3 1.103, mixed-4m L19 1.092, src-4m L19 1.058, json-4m L3 1.036.
  Losses remain on json-1m L19 (0.879), mixed-64k L1/L3/L9 (0.880 / 0.904 / 0.906),
  bin-64k L1–L19 (0.926–0.976), json-4m L19 (0.941), json-64k L1/L3/L19 (0.958–0.977), and
  src-64k L1 (0.974). Paired against round 5's code in one process across all 48 frames
  (`bench/results/round6-paired-2026-11-25.txt`): **+15.6%** geometric mean (0.888 → 1.026;
  median 0.891 → 1.006, 21 wins / 14 ties / 13 losses), gaining +17.6% on bin, +17.2% on
  json, +14.8% on src, and +12.1% on mixed. The target of this round, beating libzstd's
  median, was reached.
- **Compression (levels 1, 3, 9, 19):** encoder unchanged in round 6; all ratios are
  byte-identical to round 5's. Speeds in the round 6 run: level 1 0.57–0.62 of libzstd's
  (0.57–0.78 at equal ratio), level 3 0.38–0.72, level 9 0.82–1.30 (1.05–1.30 on 64 KiB,
  0.82–0.97 on 1–4 MiB), level 19 0.76–21.00 (4–13% worse ratio).
- **WebAssembly:** the direct emitter takes 0.94–1.57 of the LLVM route's time (round 5:
  1.07–1.55), beating LLVM on json-1m.19 (2,134 vs 2,029 MB/s, 0.944× time). Decompression
  throughput rose substantially on both routes (direct: json-1m.3 1,093 → 1,780 MB/s,
  json-1m.19 1,545 → 2,134 MB/s, bin-1m.3 300 → 526 MB/s, mixed-4m.3 383 → 975 MB/s,
  mixed-4m.19 623 → 1,006 MB/s).
- **Verification:** `0` `unsafe` in `zstd/`, `0` `$zstd::*` trap sites on both `--target c`
  and `--target wasm` (`tools/sites.py`, `--require-noabort`), 17 proven Lean laws (+ 2
  tested, 0 failed), 1,791 / 1,791 corpus frames exact across native C, ASan/UBSan, and
  both Wasm routes, 800,000 differential fuzz runs + 80,000 forced-X2 fuzz runs against
  libzstd 1.5.7 with 0 wrong.

## Round 6 against round 5

Paired: round 5's `zstd/` (`f90fedb604`) and round 6's (`5470dff0e7`), built into one
binary (`bench/ab/build_d.sh`), alternating with libzstd every round across all 48 frames,
9 rounds of 60 ms under the host lock (`bench/results/round6-paired-2026-11-25.txt`).

| | round 5 (`zstd/` f90fedb604) | round 6 (`zstd/` 5470dff0e7) |
|---|---:|---:|
| decompression, median over 48 frames, paired run | 0.891 | 1.006 |
| decompression, geomean over 48 frames, paired run (+15.6%) | 0.888 | 1.026 |
| decompression, paired run: wins / ties / losses | 2 / 2 / 44 | 21 / 14 / 13 |
| decompression, median over 48 frames, `bench/run.sh` | 0.896 | 1.003 |
| decompression, geomean over 48 frames, `bench/run.sh` | 0.894 | 1.017 |
| decompression, `bench/run.sh`: wins / ties / losses | 3 / 1 / 44 | 18 / 17 / 13 |
| decompression by corpus, `bench/run.sh`: bin / json / mixed / src | 0.96 / 0.85 / 0.90 / 0.92 | 1.10 / 0.98 / 1.00 / 1.03 |
| decompression by level, `bench/run.sh`: L1 / L3 / L9 / L19 | 0.89 / 0.90 / 0.90 / 0.93 | 1.01 / 1.02 / 1.00 / 1.02 |

**What changed** (each step verified A/B in one process against the step before it).
- **Fused sequence decode-and-execute loop** (`execSeqFast` in `zstd/sequences.clvr`):
  replaces the `SEQ_BATCH = 4` round-trip through `WS_SEQ` and `WS_STATE` whenever
  `left > 1`, `ptr >= start + 16`, and `op <= dst.len - 32` (falling back to
  `decodeSeqBatch` + `execSeqBatch` only for the last few sequences). Key details that
  made the fused loop win where rounds 2 and 5's attempts lost:
  - Repeat-offset selection written as balanced two-way `if/else` selects (`rep01`, `rep23`,
    `rep`), verified in ARM64 assembly to compile to branchless `csel` instructions instead
    of a mispredicting branch tree (fixing that alone swung `src-1m.3` from 0.775× to 1.048×).
  - Pre-shifting `w0 = bits << (cons & 63)` and `w0s = w0 >> 1` in parallel with the three
    L1 FSE table loads, plus a branchless 3-instruction `bitReload` (`ptr -= k; bits =
    loadLe64(ptr); cons &= 7`).
  - Reverse-pair 32-byte literal copies (`wildLits` stores the upper 16 bytes before the
    lower 16 bytes) so LLVM emits inline NEON `ldp`/`stp` instead of `bl _memcpy`, keeping
    the hot loop free of function calls and register spills.
  - Unconditional 32-byte match copy for `off >= 16` (removing the mispredicting `ml > 16`
    branch), 32-byte unrolled `wildMatch16`, and `off == 1` byte-broadcast (`b *%
    0x0101010101010101u64`) in `copyMatchShort`.
- **11-bit Huffman tables, sentinel-bit 5-step decode, and lower X2 threshold**
  (`zstd/huffman.clvr`, `zstd/literals.clvr`, `zstd/workspace.clvr`, `zstd/bitstream.clvr`):
  - `readHuffmanTree` now builds `tlog = 11` (2,048 entries, half the table size and build
    cost) whenever the tree's `tl <= 11` (all standard Zstandard frames), using 64-bit
    `storeLe64` for runs of 4+ entries; `tlog = 12` stays as fallback.
  - `buildHufX2` is 4-way unrolled with 64-bit loads/stores, and `X2_MIN` drops from
    16,384 to 2,048 literals so medium-sized blocks use the two-symbol decoder.
  - Dedicated `tl == 11` four-stream decoders (`decodeHuf4_11` with `huf5x11`, and
    `decodeHuf4X2_11` with `huf5X2` + single-stream X2 tail `hufTailX2`): five steps per
    refill using sentinel-bit `ctz(w)` (`(bits | 1) << cons`, eliminating per-stream bit
    counters and 16 bit-length adds), zero per-step output bounds branches, and direct
    dispatch from `decodeLiterals` (separating the 11-bit hot path from 12-bit fallback).
  - `bitInit` moved out of line (`fun` instead of `inline fun`) to avoid 4× duplicated
    short-word loops inside the four-stream entry points.
- **Precomputed predefined FSE tables and lazy `WS_NORM` zeroing** (`zstd/fse.clvr`,
  `zstd/sequences.clvr`):
  - `copyPredefTable` copies static `LL_PREDEF_TBL`, `OF_PREDEF_TBL`, `ML_PREDEF_TBL`
    arrays for mode-0 sequence tables instead of rebuilding them from normalized counts.
  - `readNCount` zeroes only skipped zero-count slots instead of clearing all 512 bytes of
    `WS_NORM` up front.

**Tried and rejected in round 6** (each measured in one process).
- **Optimized batched sequence loop (`SEQ_BATCH = 4`)** with fast reloads and 32-byte
  copies: +6.1% over round 5, beaten by the fused `csel` loop (+17.4% on the same subset).
- **Unconditional 32-byte literal copies in `execSeqFast`** (removing `if (ll > 16)`):
  slower on short-literal frames (`json-1m.19` 0.880 vs 0.924, `mixed-1m.3` 0.971 vs 1.027,
  `src-4m.3` 1.054 vs 1.128); kept `if (ll > 16)`.
- **Fast `bitReload` in `decodeFseWeights` + shared `remDst = dst.len - op` local in
  `execSeqFast`**: -1.6% geomean across 16 frames (1.011× vs 1.027×, extra live value in
  the hot sequence loop); reverted.

## Summary tables

**Decompression** (Clever / libzstd DCtx speed; above 1 means Clever is faster):

| | level 1 | level 3 | level 9 | level 19 |
|---|---:|---:|---:|---:|
| median | 1.01 | 1.02 | 1.00 | 1.02 |
| range | 0.88–1.15 | 0.90–1.22 | 0.91–1.17 | 0.88–1.31 |

By corpus (median over its levels and sizes): bin 1.10, json 0.98, mixed 1.00, src 1.03; over all 48 frames: 1.003.

**Compression** (Clever / libzstd):

| | level 1 | level 3 | level 9 | level 19 |
|---|---:|---:|---:|---:|
| speed at the same level | 0.57–0.62 | 0.38–0.72 | 0.82–1.30 | 0.76–21.00 |
| Clever's ratio vs libzstd's, same level | -2.5%–+2.6% | -5.7%–+0.0% | -7.0%–+3.9% | -13.2%–-4.0% |
| speed against libzstd's lowest level reaching Clever's ratio | 0.57–0.78 | 0.20–0.71 | 0.10–14.13 | 0.02–4.69 |

At equal or better ratio, Clever is faster on: json-64k L9 (14.13), json-64k L19 (4.69).

## Round 5 against round 4 (for the record)

Paired: round 4's `zstd/` and round 5's, built into one binary each run, alternating with
libzstd every round, under the host lock (`bench/ab/`: `build_d.sh` and `build_c.sh` link both builds and libzstd into one binary; 9 rounds of 40 or
60 ms). Two identical builds differ by about 1%.

| | round 4 (`zstd/` 5b2890547f) | round 5 |
|---|---:|---:|
| decompression, median over 48 frames, paired run (quiet; under load) | 0.859; 0.823 | 0.894; 0.822 |
| decompression, median over 48 frames, `bench/run.sh` | 0.855 | 0.896 |
| decompression, `bench/run.sh`: wins / ties / losses | 2 / 1 / 45 | 3 / 1 / 44 |
| decompression by corpus, `bench/run.sh`: bin / json / mixed / src | 0.94 / 0.82 / 0.85 / 0.87 | 0.96 / 0.85 / 0.90 / 0.92 |
| compression speed, round 5 / round 4, paired (36 rows, L1/L3/L9), two runs | | 0.996, 0.996 |
| level 1 ratio vs libzstd's | -5.8%–+0.7% | -2.5%–+2.6% |
| level 3 ratio vs libzstd's | -7.0%–-0.2% | -5.7%–+0.0% |

**What changed** (each measured A/B in one process against the step before it).
- **Huffman tail** (`hufTail`): the four-stream loops stop as soon as one stream has fewer
  than 8 bytes left. On mixed content the streams' lengths in bytes differ a lot, and
  5–21% of a section's literals were then decoded one symbol per reload, with a branchy
  reload each. The tail now decodes four symbols per branch-free reload, then four per
  reload clamped at the stream's start, then the rest of the stream from one word with no
  reload. Mixed frames +9–11%, the rest +1%.
- **Sequence batches of 4** (`SEQ_BATCH`, was 128): decoding a batch is a long dependent
  chain with few instructions per cycle; executing it is independent work. With 128 the
  two loops never overlap; with 3–6 the processor runs one batch's copies while it
  decodes the next, as libzstd's fused loop lets it. Measured: 2 0.99×, 3 1.04×, 4 1.05×,
  6 1.05×, 8 1.01×, 16–32 1.00×; source code at 4: +6–9%.
- **Encoder, levels 1–4:** libzstd's immediate repeat after each match (the second repeat
  offset, 4+ bytes, no literals, no table lookup), and candidates accepted from 4 equal
  bytes (the minimum match only sets what is hashed). Ratio: bin L1 -4.8% → +1.6% and
  mixed L1 -0.5% → +2.1% of libzstd's, bin L3 -3.3% → 0.0%. Speed level; json-1m 4–7%
  slower (more, shorter sequences).

**Where the time was in round 5** (`sample` of libzstd's own functions on the same frames, and of
Clever's with its loops out of line, converted to µs per MB of output):
- json-1m L19: Huffman 148 (Clever) vs 95 (libzstd), sequences 61 vs 58, XXH64 44 vs 37.
  libzstd decodes almost every block with its two-symbol decoder; Clever used it only for
  sections of 16 Ki literals or more, because building its 4096-entry table cost more
  than it saved on smaller ones (lowering the threshold to 2–4 Ki: 0.95–0.96×).
- src-1m L3: sequences about 550 vs 470; the rest within 10 µs.

**Tried and rejected in round 5** (each slower or level, measured in one process).
- **A lean sequence loop** (branch-free reloads while 32 bytes of stream are left; no
  per-sequence checks): 0.70–0.80×. Bisected: even an exact copy of the current loop
  placed first ran 0.72×. In the fast build clang compiles the repeat-offset choice to
  `csel`s after inlining; in the copies it made a branch tree, and those branches
  mispredict. Written as three two-way choices (which clang turns into `csel`s) the lean
  loop recovered to 0.92×, with the table bases and repeat offsets spilled.
- **The repeat-offset choice as masks** in the current loop: 0.97×.
- **The checksum (XXH64 stripes) hashed inside the sequence decoding loop**, in its idle
  slots: 0.76× on source (the loop spills), +3–15% on json and mixed. A software-pipelined
  XXH64 (each stripe's product one stripe ahead, 5-cycle lane chain instead of 7): 1.00×.
- **Decoder state kept in registers between batches** (a tuple in and out instead of the
  workspace slots): 0.99× against batches of 4. **Double-buffered batches** (decode batch
  i + 1 before executing batch i): 0.95×.
- **FSE states as workspace indices** (one base register for the three tables): 1.00×.
- **The four-stream Huffman loops with masked stores** (no per-step bounds branch, 13
  compares per round instead of ~40): 1.00× (mixed +6%, json-64k -5%). Their speed is the
  per-stream chain of load and shift, which libzstd's loops share.
- **Level 1 table loads one step ahead** (libzstd's pipelining; byte-identical frames):
  1.00×; its table (64 KiB) is in L1 already. **Level 9 candidates filtered on 4 bytes
  with the length of short matches inline** (no `matchLen` call): 1.00×.

## Round 4 against round 3 (for the record)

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
  3's table logs as constants (`parsers_fixed.clvr`, generated by `tools/gen_parsers.py`).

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
| Load | Round 6: load 4.92 3.46 3.96 at the start of `bench/run.sh`, 5.96 4.83 4.46 at the end; serialized through the host lock (`tools/heavy.sh`) |
| Clever | `../cleverlang/.lake/build/bin/clever`, sha256 `0fac8f23…27a4c5` (the binary of round 4) (tests/unit/clever.lock records `a05edc33…c75514`, round 3's; round 3's sources give the same `dist/clever_zstd.c` with both), `CLEVER_TV=strict` |
| C | Clever's `clever c` output and the harnesses: Apple clang 21.0.0, `-O3 -mcpu=native` |
| libzstd | 1.5.7, Homebrew's prebuilt bottle (`/opt/homebrew/lib/libzstd.dylib`, its own build flags), through the C API |
| Wasm | Node v24.14.1 (V8) with `--no-maglev`; `clever wasm` (LLVM) and `clever wasm --direct`, both with `--require-noabort` |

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

## Full results (round 6)

### Decompression (MB/s of output)

| Input | Level | Ratio | Clever | libzstd DCtx | libzstd one-shot | Clever / DCtx |
|---|---:|---:|---:|---:|---:|---:|
| bin-1m | 1 | 3.52 | 2,039 | 1,912 | 1,927 | 1.064 |
| bin-1m | 3 | 3.88 | 2,051 | 1,854 | 1,870 | 1.103 |
| bin-1m | 9 | 4.23 | 2,216 | 2,048 | 2,073 | 1.080 |
| bin-1m | 19 | 4.75 | 1,990 | 1,621 | 1,638 | 1.233 |
| bin-4m | 1 | 3.63 | 2,035 | 1,766 | 1,770 | 1.152 |
| bin-4m | 3 | 4.08 | 2,064 | 1,698 | 1,705 | 1.216 |
| bin-4m | 9 | 4.55 | 2,195 | 1,872 | 1,876 | 1.173 |
| bin-4m | 19 | 5.14 | 2,016 | 1,537 | 1,544 | 1.306 |
| bin-64k | 1 | 2.90 | 1,707 | 1,852 | 1,828 | 0.926 |
| bin-64k | 3 | 2.99 | 1,774 | 1,834 | 1,832 | 0.966 |
| bin-64k | 9 | 3.16 | 1,749 | 1,811 | 1,810 | 0.970 |
| bin-64k | 19 | 3.53 | 1,486 | 1,510 | 1,500 | 0.976 |
| json-1m | 1 | 5.32 | 4,140 | 4,136 | 4,130 | 1.003 |
| json-1m | 3 | 5.05 | 3,205 | 3,256 | 3,259 | 1.018 |
| json-1m | 9 | 5.21 | 2,845 | 2,968 | 2,994 | 0.982 |
| json-1m | 19 | 5.68 | 4,370 | 4,973 | 4,908 | 0.879 |
| json-4m | 1 | 4.24 | 3,723 | 3,683 | 3,715 | 1.012 |
| json-4m | 3 | 4.12 | 2,795 | 2,683 | 2,718 | 1.036 |
| json-4m | 9 | 4.10 | 2,460 | 2,414 | 2,429 | 1.016 |
| json-4m | 19 | 4.50 | 3,460 | 3,657 | 3,691 | 0.941 |
| json-64k | 1 | 5.49 | 3,410 | 3,538 | 3,489 | 0.968 |
| json-64k | 3 | 5.48 | 3,356 | 3,449 | 3,413 | 0.977 |
| json-64k | 9 | 5.55 | 3,115 | 3,180 | 3,170 | 0.985 |
| json-64k | 19 | 6.03 | 3,644 | 3,797 | 3,771 | 0.958 |
| mixed-1m | 1 | 3.23 | 1,932 | 1,976 | 1,983 | 0.983 |
| mixed-1m | 3 | 3.78 | 1,800 | 1,805 | 1,800 | 0.997 |
| mixed-1m | 9 | 4.11 | 1,927 | 1,935 | 1,938 | 0.994 |
| mixed-1m | 19 | 4.37 | 1,610 | 1,545 | 1,553 | 1.039 |
| mixed-4m | 1 | 3.19 | 1,772 | 1,745 | 1,752 | 1.026 |
| mixed-4m | 3 | 3.86 | 1,614 | 1,641 | 1,645 | 0.984 |
| mixed-4m | 9 | 4.26 | 1,758 | 1,775 | 1,773 | 0.996 |
| mixed-4m | 19 | 4.55 | 1,683 | 1,539 | 1,537 | 1.092 |
| mixed-64k | 1 | 2.46 | 1,635 | 1,857 | 1,852 | 0.880 |
| mixed-64k | 3 | 2.60 | 1,613 | 1,781 | 1,772 | 0.904 |
| mixed-64k | 9 | 2.78 | 1,557 | 1,717 | 1,710 | 0.906 |
| mixed-64k | 19 | 2.97 | 1,441 | 1,415 | 1,414 | 1.017 |
| src-1m | 1 | 3.37 | 2,062 | 1,984 | 2,000 | 1.030 |
| src-1m | 3 | 3.80 | 1,735 | 1,673 | 1,688 | 1.037 |
| src-1m | 9 | 4.30 | 1,886 | 1,859 | 1,856 | 1.015 |
| src-1m | 19 | 4.68 | 1,221 | 1,236 | 1,231 | 0.985 |
| src-4m | 1 | 3.52 | 1,864 | 1,737 | 1,768 | 1.046 |
| src-4m | 3 | 3.93 | 1,696 | 1,615 | 1,616 | 1.043 |
| src-4m | 9 | 4.57 | 1,945 | 1,860 | 1,874 | 1.051 |
| src-4m | 19 | 5.10 | 1,871 | 1,774 | 1,780 | 1.058 |
| src-64k | 1 | 2.92 | 1,539 | 1,589 | 1,605 | 0.974 |
| src-64k | 3 | 3.11 | 1,464 | 1,511 | 1,494 | 0.997 |
| src-64k | 9 | 3.36 | 1,425 | 1,433 | 1,424 | 0.993 |
| src-64k | 19 | 3.48 | 1,346 | 1,401 | 1,396 | 0.989 |

Median Clever / DCtx over 48 frames: 1.003 (min 0.879, max 1.306).

### Compression (MB/s of input)

At the same level, and against libzstd's lowest level whose ratio on that input is at least Clever's.

| Input | Level | Clever MB/s | Clever ratio | libzstd MB/s | libzstd ratio | Clever / libzstd speed | libzstd at >= Clever's ratio | Clever / that speed |
|---|---:|---:|---:|---:|---:|---:|---|---:|
| bin-1m | 1 | 480.4 | 3.572 | 832.3 | 3.516 | 0.575 | L2 (3.775), 672.8 MB/s | 0.702 |
| bin-1m | 3 | 332.2 | 3.881 | 655.7 | 3.882 | 0.508 | L3 (3.882), 678.5 MB/s | 0.497 |
| bin-1m | 9 | 98.1 | 4.140 | 116.7 | 4.232 | 0.844 | L6 (4.148), 179.5 MB/s | 0.552 |
| bin-1m | 19 | 12.6 | 4.228 | 6.7 | 4.744 | 1.856 | L8 (4.229), 120.7 MB/s | 0.103 |
| bin-4m | 1 | 485.3 | 3.693 | 813.7 | 3.638 | 0.592 | L2 (3.923), 691.8 MB/s | 0.698 |
| bin-4m | 3 | 373.0 | 4.063 | 616.0 | 4.076 | 0.598 | L3 (4.076), 609.1 MB/s | 0.598 |
| bin-4m | 9 | 85.2 | 4.411 | 104.4 | 4.557 | 0.816 | L7 (4.446), 140.3 MB/s | 0.607 |
| bin-4m | 19 | 4.5 | 4.554 | 5.1 | 5.144 | 0.873 | L9 (4.557), 114.9 MB/s | 0.039 |
| bin-64k | 1 | 626.1 | 2.887 | 1,080.9 | 2.898 | 0.577 | L1 (2.898), 1,083.3 MB/s | 0.580 |
| bin-64k | 3 | 471.1 | 2.989 | 940.0 | 2.988 | 0.500 | L4 (3.033), 868.6 MB/s | 0.542 |
| bin-64k | 9 | 132.5 | 3.048 | 120.0 | 3.165 | 1.100 | L5 (3.104), 304.7 MB/s | 0.430 |
| bin-64k | 19 | 58.9 | 3.059 | 7.9 | 3.526 | 7.797 | L5 (3.104), 340.8 MB/s | 0.177 |
| json-1m | 1 | 1,133.1 | 5.245 | 1,959.4 | 5.319 | 0.577 | L1 (5.319), 1,977.7 MB/s | 0.573 |
| json-1m | 3 | 384.5 | 5.030 | 1,007.5 | 5.051 | 0.381 | L1 (5.319), 1,939.0 MB/s | 0.198 |
| json-1m | 9 | 222.4 | 5.153 | 232.7 | 5.206 | 0.956 | L1 (5.319), 1,956.0 MB/s | 0.114 |
| json-1m | 19 | 53.9 | 5.199 | 5.3 | 5.680 | 10.285 | L1 (5.319), 1,943.8 MB/s | 0.027 |
| json-4m | 1 | 1,051.8 | 4.164 | 1,701.0 | 4.271 | 0.619 | L1 (4.271), 1,684.5 MB/s | 0.616 |
| json-4m | 3 | 376.2 | 4.091 | 739.8 | 4.119 | 0.508 | L1 (4.271), 1,635.0 MB/s | 0.228 |
| json-4m | 9 | 165.0 | 4.070 | 169.2 | 4.100 | 0.974 | L1 (4.271), 1,655.6 MB/s | 0.100 |
| json-4m | 19 | 29.4 | 4.093 | 5.6 | 4.498 | 5.732 | L1 (4.271), 1,697.0 MB/s | 0.017 |
| json-64k | 1 | 1,101.6 | 5.434 | 1,800.6 | 5.492 | 0.612 | L1 (5.492), 1,807.6 MB/s | 0.609 |
| json-64k | 3 | 638.5 | 5.464 | 1,353.1 | 5.477 | 0.473 | L1 (5.492), 1,805.9 MB/s | 0.353 |
| json-64k | 9 | 260.2 | 5.763 | 248.0 | 5.548 | 1.049 | L15 (5.948), 18.4 MB/s | 14.130 |
| json-64k | 19 | 85.0 | 5.789 | 4.0 | 6.031 | 20.996 | L15 (5.948), 18.1 MB/s | 4.689 |
| mixed-1m | 1 | 561.2 | 3.292 | 937.0 | 3.225 | 0.595 | L2 (3.503), 714.8 MB/s | 0.781 |
| mixed-1m | 3 | 323.8 | 3.610 | 599.4 | 3.799 | 0.538 | L3 (3.799), 601.9 MB/s | 0.534 |
| mixed-1m | 9 | 128.3 | 3.871 | 135.7 | 4.147 | 0.941 | L5 (3.987), 267.0 MB/s | 0.479 |
| mixed-1m | 19 | 33.9 | 3.909 | 7.3 | 4.380 | 4.613 | L5 (3.987), 266.5 MB/s | 0.127 |
| mixed-4m | 1 | 553.8 | 3.273 | 894.5 | 3.190 | 0.619 | L2 (3.519), 727.3 MB/s | 0.760 |
| mixed-4m | 3 | 375.7 | 3.677 | 541.2 | 3.901 | 0.693 | L3 (3.901), 540.3 MB/s | 0.694 |
| mixed-4m | 9 | 121.7 | 4.012 | 129.4 | 4.315 | 0.942 | L5 (4.100), 253.7 MB/s | 0.477 |
| mixed-4m | 19 | 14.5 | 4.098 | 6.5 | 4.578 | 2.169 | L5 (4.100), 261.3 MB/s | 0.055 |
| mixed-64k | 1 | 594.1 | 2.470 | 1,048.7 | 2.461 | 0.569 | L2 (2.543), 911.4 MB/s | 0.656 |
| mixed-64k | 3 | 383.5 | 2.592 | 788.7 | 2.596 | 0.488 | L3 (2.596), 788.9 MB/s | 0.485 |
| mixed-64k | 9 | 162.8 | 2.685 | 139.3 | 2.783 | 1.163 | L5 (2.729), 290.7 MB/s | 0.563 |
| mixed-64k | 19 | 89.6 | 2.688 | 8.2 | 2.975 | 10.927 | L5 (2.729), 293.2 MB/s | 0.305 |
| src-1m | 1 | 436.9 | 3.401 | 708.6 | 3.371 | 0.617 | L2 (3.579), 563.1 MB/s | 0.771 |
| src-1m | 3 | 328.5 | 3.773 | 509.1 | 3.805 | 0.643 | L3 (3.805), 512.2 MB/s | 0.639 |
| src-1m | 9 | 107.0 | 4.253 | 120.2 | 4.301 | 0.894 | L8 (4.299), 120.6 MB/s | 0.890 |
| src-1m | 19 | 19.6 | 4.327 | 9.0 | 4.682 | 2.154 | L10 (4.329), 95.7 MB/s | 0.204 |
| src-4m | 1 | 433.1 | 3.528 | 700.8 | 3.517 | 0.624 | L2 (3.696), 562.7 MB/s | 0.777 |
| src-4m | 3 | 350.7 | 3.890 | 486.4 | 3.927 | 0.719 | L3 (3.927), 490.6 MB/s | 0.711 |
| src-4m | 9 | 71.7 | 4.485 | 79.1 | 4.567 | 0.884 | L8 (4.547), 83.7 MB/s | 0.872 |
| src-4m | 19 | 3.6 | 4.645 | 4.6 | 5.100 | 0.760 | L11 (4.648), 51.4 MB/s | 0.068 |
| src-64k | 1 | 539.5 | 2.939 | 893.2 | 2.919 | 0.602 | L2 (2.995), 747.4 MB/s | 0.721 |
| src-64k | 3 | 380.9 | 3.106 | 685.0 | 3.111 | 0.552 | L3 (3.111), 698.5 MB/s | 0.550 |
| src-64k | 9 | 122.3 | 3.297 | 95.6 | 3.365 | 1.296 | L6 (3.314), 171.4 MB/s | 0.713 |
| src-64k | 19 | 83.2 | 3.309 | 7.1 | 3.479 | 11.775 | L6 (3.314), 180.7 MB/s | 0.466 |

### WebAssembly: `clever wasm --direct` against the LLVM route (Node/V8)

| Workload | Input | direct MB/s | LLVM MB/s | direct / LLVM time |
|---|---|---:|---:|---:|
| decompress | src-1m.3.zst | 723 | 837 | 1.226 |
| decompress | src-1m.19.zst | 475 | 638 | 1.378 |
| compress L1 | src-1m | 138 | 189 | 1.366 |
| compress L3 | src-1m | 164 | 206 | 1.290 |
| decompress | json-1m.3.zst | 1,780 | 1,833 | 1.064 |
| decompress | json-1m.19.zst | 2,134 | 2,029 | 0.944 |
| compress L1 | json-1m | 487 | 818 | 1.569 |
| compress L3 | json-1m | 186 | 249 | 1.323 |
| decompress | bin-1m.3.zst | 526 | 671 | 1.272 |
| decompress | bin-1m.19.zst | 544 | 693 | 1.265 |
| compress L1 | bin-1m | 190 | 263 | 1.396 |
| compress L3 | bin-1m | 189 | 241 | 1.299 |
| decompress | mixed-4m.3.zst | 975 | 1,089 | 1.134 |
| decompress | mixed-4m.19.zst | 1,006 | 1,236 | 1.213 |
| compress L1 | mixed-4m | 190 | 257 | 1.411 |
| compress L3 | mixed-4m | 198 | 263 | 1.390 |
