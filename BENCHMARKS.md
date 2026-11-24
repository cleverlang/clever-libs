# Benchmarks

Clever's Zstandard against libzstd 1.5.7, in process, on one machine. The numbers are for
round 5: the code whose `zstd/` tree is `f90fedb604`. The raw log is
`bench/results/round5-2026-11-24.txt`. Rounds 1–4 are beside it (`zstd/` trees
e145757bf7, 4e54d240f2, fd12284721 and 5b2890547f), and `bench/run.sh` reproduces any of them.

**Summary.**
- **Decompression:** libzstd is still faster on most frames: 3 wins, 1 tie, 44 losses
  (round 4: 2 / 1 / 45; a win is above 1.02, a tie 0.98–1.02). Clever runs at 0.755–1.050
  of its speed, median 0.896 (round 4: 0.855). Wins: bin-4m L19 1.050, bin-1m L19 1.032,
  bin-4m L3 1.026; tie: bin-1m L3 0.981. Paired against round 4's code in one process,
  all 48 frames: +4.3% (geometric mean) on a quieter host, +4% to +14% on the mixed frames,
  +3% to +7% on source code; repeated after the audit fix below under load 10–16: +1.3%
  (the pre-fix build in that same run: -0.9%, so that run's noise is a few percent).
  The target of this round, beating libzstd's median, was not reached.
- **Compression, levels 1 and 3:** speed unchanged (paired against round 4: 0.996 in both
  runs; json-1m 3–7% slower), ratio better. Level 1 is now within -2.5%..+2.6% of
  libzstd's ratio (round 4: -5.8%..+0.7%) and above it on bin and mixed 1–4 MiB; level 3
  within -5.7%..0.0% (round 4: -7.0%..-0.2%). Speed: level 1 0.56–0.62 of libzstd's,
  level 3 0.39–0.70. Against libzstd's lowest level reaching Clever's ratio, level 1 is
  0.56–0.80 (round 4: 0.53–0.81 with lower ratios).
- **Compression, level 9:** frames byte-identical to round 4's, speed the same within the
  noise (paired: 0.996–1.000): faster than libzstd on the four 64 KiB inputs (1.05–1.34);
  0.85–0.97 on the 1–4 MiB ones except mixed-1m (1.00, a tie). Pushing those past 1.00 was
  a target of this round; it was not reached.
- **Compression, level 19:** round 4's code; faster than libzstd on 11 of 12 inputs (src-4m
  0.98), 4–13% worse ratio.
- **WebAssembly:** the direct emitter takes 1.07–1.55 of the LLVM route's time (round 4:
  0.99–1.54); this run's host load was 10–16, and the wasm rows moved most between runs
  (bin-1m.3 1.27 in round 4, 1.40 and 1.55 in round 5's two runs). Not investigated.
- **Audit fix (no trap left on wasm):** an independent audit found two reachable trap sites
  on the wasm target, in the two-symbol Huffman step (`hufStep2`, there since round 2) and
  in round 5's new Huffman tail. Both table loads are now self-checking (`wsLoad32`,
  `wsLoad16`); `tools/sites.py --target wasm` reports 0, and `tests/run.sh` now fails on any
  wasm site, builds both wasm routes with `--require-noabort`, and runs Node with
  `--no-maglev`. The size exports (`clever_zstd_dctx_size`, `clever_zstd_cctx_size`,
  `clever_zstd_compress_bound`) are now `@noabort(strict)`, proven, and listed in
  `tests/noabort.expect`. The numbers on this page are for the fixed code.

## Round 5 against round 4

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

**Where the time is now** (`sample` of libzstd's own functions on the same frames, and of
Clever's with its loops out of line, converted to µs per MB of output):
- json-1m L19: Huffman 148 (Clever) vs 95 (libzstd), sequences 61 vs 58, XXH64 44 vs 37.
  libzstd decodes almost every block with its two-symbol decoder; Clever uses it only for
  sections of 16 Ki literals or more, because building its 4096-entry table costs more
  than it saves on smaller ones (lowering the threshold to 2–4 Ki: 0.95–0.96×).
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

## Summary tables

**Decompression** (Clever / libzstd DCtx speed; above 1 means Clever is faster):

| | level 1 | level 3 | level 9 | level 19 |
|---|---:|---:|---:|---:|
| median | 0.89 | 0.90 | 0.90 | 0.93 |
| range | 0.79–0.96 | 0.76–1.03 | 0.86–0.97 | 0.76–1.05 |

By corpus (median over its levels and sizes): bin 0.96, json 0.85, mixed 0.90, src 0.92; over all 48 frames: 0.896.

**Compression** (Clever / libzstd):

| | level 1 | level 3 | level 9 | level 19 |
|---|---:|---:|---:|---:|
| speed at the same level | 0.56–0.62 | 0.39–0.70 | 0.85–1.33 | 0.98–20.78 |
| Clever's ratio vs libzstd's, same level | -2.5%–+2.6% | -5.7%–+0.0% | -7.0%–+3.9% | -13.2%–-4.0% |
| speed against libzstd's lowest level reaching Clever's ratio | 0.56–0.80 | 0.20–0.71 | 0.10–14.19 | 0.02–4.62 |

At equal or better ratio, Clever is faster on: json-64k L9 (14.19), json-64k L19 (4.62).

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
| Load | Round 5: the host was shared with other sessions' builds and test suites throughout (load 10.2–14.8 at the start of `bench/run.sh`, 9.5–16.0 at the end). The host lock (`tools/heavy.sh`) kept other heavy jobs off while each section ran; the paired runs (round 4 against round 5 in one process) are the comparison to trust |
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

## Full results (round 5)

### Decompression (MB/s of output)

| Input | Level | Ratio | Clever | libzstd DCtx | libzstd one-shot | Clever / DCtx |
|---|---:|---:|---:|---:|---:|---:|
| bin-1m | 1 | 3.52 | 1,774 | 1,901 | 1,926 | 0.907 |
| bin-1m | 3 | 3.88 | 1,789 | 1,839 | 1,853 | 0.981 |
| bin-1m | 9 | 4.23 | 1,880 | 2,010 | 2,063 | 0.940 |
| bin-1m | 19 | 4.75 | 1,635 | 1,583 | 1,611 | 1.032 |
| bin-4m | 1 | 3.63 | 1,678 | 1,740 | 1,770 | 0.962 |
| bin-4m | 3 | 4.08 | 1,734 | 1,699 | 1,721 | 1.026 |
| bin-4m | 9 | 4.55 | 1,831 | 1,901 | 1,925 | 0.967 |
| bin-4m | 19 | 5.14 | 1,613 | 1,530 | 1,548 | 1.050 |
| bin-64k | 1 | 2.90 | 1,676 | 1,899 | 1,889 | 0.885 |
| bin-64k | 3 | 2.99 | 1,649 | 1,880 | 1,876 | 0.879 |
| bin-64k | 9 | 3.16 | 1,624 | 1,836 | 1,831 | 0.885 |
| bin-64k | 19 | 3.53 | 1,373 | 1,553 | 1,553 | 0.884 |
| json-1m | 1 | 5.32 | 3,658 | 4,282 | 4,305 | 0.856 |
| json-1m | 3 | 5.05 | 2,916 | 3,529 | 3,560 | 0.828 |
| json-1m | 9 | 5.21 | 2,935 | 3,326 | 3,330 | 0.886 |
| json-1m | 19 | 5.68 | 3,869 | 5,058 | 5,063 | 0.765 |
| json-4m | 1 | 4.24 | 3,131 | 3,704 | 3,746 | 0.849 |
| json-4m | 3 | 4.12 | 2,295 | 2,716 | 2,760 | 0.847 |
| json-4m | 9 | 4.10 | 2,224 | 2,419 | 2,448 | 0.919 |
| json-4m | 19 | 4.50 | 2,880 | 3,761 | 3,811 | 0.763 |
| json-64k | 1 | 5.49 | 2,940 | 3,554 | 3,532 | 0.828 |
| json-64k | 3 | 5.48 | 2,893 | 3,472 | 3,462 | 0.833 |
| json-64k | 9 | 5.55 | 2,810 | 3,208 | 3,195 | 0.876 |
| json-64k | 19 | 6.03 | 3,007 | 3,783 | 3,761 | 0.796 |
| mixed-1m | 1 | 3.23 | 1,695 | 1,991 | 2,023 | 0.859 |
| mixed-1m | 3 | 3.78 | 1,637 | 1,828 | 1,853 | 0.895 |
| mixed-1m | 9 | 4.11 | 1,716 | 1,968 | 2,021 | 0.857 |
| mixed-1m | 19 | 4.37 | 1,453 | 1,536 | 1,550 | 0.951 |
| mixed-4m | 1 | 3.19 | 1,577 | 1,759 | 1,778 | 0.896 |
| mixed-4m | 3 | 3.86 | 1,467 | 1,610 | 1,611 | 0.894 |
| mixed-4m | 9 | 4.26 | 1,553 | 1,743 | 1,769 | 0.892 |
| mixed-4m | 19 | 4.55 | 1,477 | 1,522 | 1,528 | 0.954 |
| mixed-64k | 1 | 2.46 | 1,471 | 1,859 | 1,848 | 0.792 |
| mixed-64k | 3 | 2.60 | 1,345 | 1,783 | 1,775 | 0.755 |
| mixed-64k | 9 | 2.78 | 1,552 | 1,704 | 1,695 | 0.910 |
| mixed-64k | 19 | 2.97 | 1,320 | 1,413 | 1,410 | 0.935 |
| src-1m | 1 | 3.37 | 1,749 | 1,956 | 1,976 | 0.893 |
| src-1m | 3 | 3.80 | 1,680 | 1,788 | 1,805 | 0.942 |
| src-1m | 9 | 4.30 | 1,775 | 1,967 | 1,974 | 0.899 |
| src-1m | 19 | 4.68 | 1,670 | 1,809 | 1,829 | 0.925 |
| src-4m | 1 | 3.52 | 1,741 | 1,896 | 1,913 | 0.920 |
| src-4m | 3 | 3.93 | 1,666 | 1,757 | 1,764 | 0.950 |
| src-4m | 9 | 4.57 | 1,798 | 1,978 | 1,994 | 0.903 |
| src-4m | 19 | 5.10 | 1,753 | 1,911 | 1,919 | 0.922 |
| src-64k | 1 | 2.92 | 1,552 | 1,799 | 1,791 | 0.864 |
| src-64k | 3 | 3.11 | 1,514 | 1,655 | 1,651 | 0.915 |
| src-64k | 9 | 3.36 | 1,483 | 1,605 | 1,601 | 0.924 |
| src-64k | 19 | 3.48 | 1,351 | 1,451 | 1,442 | 0.934 |

Median Clever / DCtx over 48 frames: 0.896 (min 0.755, max 1.050).

### Compression (MB/s of input)

At the same level, and against libzstd's lowest level whose ratio on that input is at least Clever's.

| Input | Level | Clever MB/s | Clever ratio | libzstd MB/s | libzstd ratio | Clever / libzstd speed | libzstd at >= Clever's ratio | Clever / that speed |
|---|---:|---:|---:|---:|---:|---:|---|---:|
| bin-1m | 1 | 505.1 | 3.572 | 889.5 | 3.516 | 0.564 | L2 (3.775), 713.0 MB/s | 0.704 |
| bin-1m | 3 | 341.1 | 3.881 | 660.6 | 3.882 | 0.512 | L3 (3.882), 675.6 MB/s | 0.503 |
| bin-1m | 9 | 105.1 | 4.140 | 117.8 | 4.232 | 0.871 | L6 (4.148), 174.6 MB/s | 0.571 |
| bin-1m | 19 | 13.9 | 4.228 | 6.8 | 4.744 | 2.041 | L8 (4.229), 124.7 MB/s | 0.112 |
| bin-4m | 1 | 516.5 | 3.693 | 868.4 | 3.638 | 0.595 | L2 (3.923), 737.7 MB/s | 0.701 |
| bin-4m | 3 | 399.9 | 4.063 | 668.5 | 4.076 | 0.599 | L3 (4.076), 667.7 MB/s | 0.599 |
| bin-4m | 9 | 104.0 | 4.411 | 121.8 | 4.557 | 0.853 | L7 (4.446), 163.7 MB/s | 0.630 |
| bin-4m | 19 | 5.5 | 4.554 | 5.5 | 5.144 | 0.989 | L9 (4.557), 119.0 MB/s | 0.045 |
| bin-64k | 1 | 633.6 | 2.887 | 1,081.9 | 2.898 | 0.586 | L1 (2.898), 1,078.3 MB/s | 0.586 |
| bin-64k | 3 | 467.6 | 2.989 | 939.6 | 2.988 | 0.501 | L4 (3.033), 872.4 MB/s | 0.541 |
| bin-64k | 9 | 133.7 | 3.048 | 125.3 | 3.165 | 1.086 | L5 (3.104), 319.1 MB/s | 0.407 |
| bin-64k | 19 | 57.8 | 3.059 | 7.6 | 3.526 | 7.617 | L5 (3.104), 329.2 MB/s | 0.173 |
| json-1m | 1 | 1,133.6 | 5.245 | 1,986.5 | 5.319 | 0.572 | L1 (5.319), 1,989.6 MB/s | 0.564 |
| json-1m | 3 | 386.5 | 5.030 | 1,007.0 | 5.051 | 0.385 | L1 (5.319), 1,955.1 MB/s | 0.198 |
| json-1m | 9 | 223.6 | 5.153 | 243.5 | 5.206 | 0.913 | L1 (5.319), 1,968.6 MB/s | 0.113 |
| json-1m | 19 | 58.1 | 5.199 | 5.4 | 5.680 | 10.705 | L1 (5.319), 1,978.8 MB/s | 0.029 |
| json-4m | 1 | 1,070.6 | 4.164 | 1,736.1 | 4.271 | 0.616 | L1 (4.271), 1,759.7 MB/s | 0.606 |
| json-4m | 3 | 392.3 | 4.091 | 770.3 | 4.119 | 0.508 | L1 (4.271), 1,725.9 MB/s | 0.227 |
| json-4m | 9 | 177.1 | 4.070 | 195.9 | 4.100 | 0.909 | L1 (4.271), 1,721.6 MB/s | 0.103 |
| json-4m | 19 | 32.5 | 4.093 | 5.7 | 4.498 | 5.779 | L1 (4.271), 1,726.9 MB/s | 0.019 |
| json-64k | 1 | 1,103.3 | 5.434 | 1,815.4 | 5.492 | 0.609 | L1 (5.492), 1,817.2 MB/s | 0.607 |
| json-64k | 3 | 641.2 | 5.464 | 1,322.0 | 5.477 | 0.484 | L1 (5.492), 1,816.2 MB/s | 0.353 |
| json-64k | 9 | 252.2 | 5.763 | 242.2 | 5.548 | 1.052 | L15 (5.948), 17.8 MB/s | 14.192 |
| json-64k | 19 | 82.4 | 5.789 | 4.0 | 6.031 | 20.777 | L15 (5.948), 17.8 MB/s | 4.625 |
| mixed-1m | 1 | 540.7 | 3.292 | 923.1 | 3.225 | 0.591 | L2 (3.503), 694.1 MB/s | 0.781 |
| mixed-1m | 3 | 315.3 | 3.610 | 576.3 | 3.799 | 0.542 | L3 (3.799), 584.1 MB/s | 0.534 |
| mixed-1m | 9 | 121.7 | 3.871 | 119.4 | 4.147 | 1.004 | L5 (3.987), 258.6 MB/s | 0.480 |
| mixed-1m | 19 | 27.1 | 3.909 | 6.3 | 4.380 | 4.300 | L5 (3.987), 250.2 MB/s | 0.110 |
| mixed-4m | 1 | 543.5 | 3.273 | 871.4 | 3.190 | 0.618 | L2 (3.519), 706.7 MB/s | 0.769 |
| mixed-4m | 3 | 364.2 | 3.677 | 523.9 | 3.901 | 0.696 | L3 (3.901), 529.7 MB/s | 0.683 |
| mixed-4m | 9 | 117.3 | 4.012 | 123.0 | 4.315 | 0.948 | L5 (4.100), 252.1 MB/s | 0.467 |
| mixed-4m | 19 | 12.3 | 4.098 | 5.9 | 4.578 | 2.119 | L5 (4.100), 254.3 MB/s | 0.049 |
| mixed-64k | 1 | 592.7 | 2.470 | 1,050.0 | 2.461 | 0.568 | L2 (2.543), 919.3 MB/s | 0.649 |
| mixed-64k | 3 | 397.5 | 2.592 | 804.1 | 2.596 | 0.493 | L3 (2.596), 805.5 MB/s | 0.493 |
| mixed-64k | 9 | 162.5 | 2.685 | 139.1 | 2.783 | 1.166 | L5 (2.729), 291.4 MB/s | 0.561 |
| mixed-64k | 19 | 86.8 | 2.688 | 8.0 | 2.975 | 10.809 | L5 (2.729), 290.8 MB/s | 0.299 |
| src-1m | 1 | 425.2 | 3.401 | 706.1 | 3.371 | 0.606 | L2 (3.579), 556.5 MB/s | 0.770 |
| src-1m | 3 | 326.7 | 3.773 | 512.7 | 3.805 | 0.639 | L3 (3.805), 513.3 MB/s | 0.627 |
| src-1m | 9 | 105.7 | 4.253 | 116.0 | 4.301 | 0.913 | L8 (4.299), 118.2 MB/s | 0.895 |
| src-1m | 19 | 16.6 | 4.327 | 7.7 | 4.682 | 2.181 | L10 (4.329), 89.8 MB/s | 0.185 |
| src-4m | 1 | 422.1 | 3.528 | 673.7 | 3.517 | 0.624 | L2 (3.696), 528.5 MB/s | 0.797 |
| src-4m | 3 | 326.3 | 3.890 | 463.8 | 3.927 | 0.703 | L3 (3.927), 462.5 MB/s | 0.706 |
| src-4m | 9 | 97.1 | 4.485 | 106.8 | 4.567 | 0.906 | L8 (4.547), 110.1 MB/s | 0.877 |
| src-4m | 19 | 5.6 | 4.645 | 5.8 | 5.100 | 0.982 | L11 (4.648), 58.3 MB/s | 0.097 |
| src-64k | 1 | 577.7 | 2.939 | 968.7 | 2.919 | 0.606 | L2 (2.995), 784.8 MB/s | 0.737 |
| src-64k | 3 | 417.7 | 3.106 | 769.7 | 3.111 | 0.549 | L3 (3.111), 770.5 MB/s | 0.551 |
| src-64k | 9 | 146.3 | 3.297 | 108.7 | 3.365 | 1.335 | L6 (3.314), 207.9 MB/s | 0.700 |
| src-64k | 19 | 95.0 | 3.309 | 8.1 | 3.479 | 11.742 | L6 (3.314), 208.2 MB/s | 0.462 |

### WebAssembly: `clever wasm --direct` against the LLVM route (Node/V8)

| Workload | Input | direct MB/s | LLVM MB/s | direct / LLVM time |
|---|---|---:|---:|---:|
| decompress | src-1m.3.zst | 855 | 926 | 1.078 |
| decompress | src-1m.19.zst | 446 | 468 | 1.073 |
| compress L1 | src-1m | 158 | 211 | 1.325 |
| compress L3 | src-1m | 161 | 200 | 1.234 |
| decompress | json-1m.3.zst | 1,093 | 1,336 | 1.217 |
| decompress | json-1m.19.zst | 1,545 | 2,208 | 1.461 |
| compress L1 | json-1m | 55 | 41 | 1.277 |
| compress L3 | json-1m | 86 | 120 | 1.450 |
| decompress | bin-1m.3.zst | 300 | 404 | 1.547 |
| decompress | bin-1m.19.zst | 353 | 489 | 1.348 |
| compress L1 | bin-1m | 124 | 167 | 1.374 |
| compress L3 | bin-1m | 96 | 124 | 1.285 |
| decompress | mixed-4m.3.zst | 383 | 473 | 1.224 |
| decompress | mixed-4m.19.zst | 623 | 748 | 1.171 |
| compress L1 | mixed-4m | 261 | 366 | 1.392 |
| compress L3 | mixed-4m | 208 | 281 | 1.335 |
