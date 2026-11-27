# Benchmarks

clever-lz4 against liblz4 1.11.1 (built from source with the same `-O3 -mcpu=native`) and
lz4_flex 0.14.2 (its safe default and its unsafe fastest mode), in process, on one
machine; and its two WebAssembly builds against each other in Node (`--no-maglev`). The
Round 2 artifact is `dist/clever_lz4.c` (sha256 `cb1b6bb7364930e3`, 0 trap lines) and
`dist/clever_lz4.wasm` (0 reachable or unreachable trap checks, 105 SIMD128 `v128`
instructions), after the full gate passed on it. The raw logs are
`bench/results/2026-11-24-native.txt` and `-wasm.txt` (Round 1 logs remain in
`bench/results/2026-11-23-*.txt`); `bench/run.sh` reproduces them and `bench/report.py`
makes these tables.

**Summary (Round 2).** A ratio is the other implementation's time over Clever's, the
median of 15 paired rounds: above 1 Clever is faster; above 1.05 a win, below 0.95 a
loss, in between a tie.

- **Against liblz4 1.11.1: 21 wins, 64 ties, 62 losses** over 147 rows (Round 1: 30 wins,
  19 ties, 98 losses — **36 fewer losses**, with **0 decompression losses across all
  sizes**).
  - *Decompression* (60 rows, 64 KiB–16 MiB): **18 wins, 42 ties, 0 losses** (`0.961` to
    `1.506`; Round 1 had 20 losses across 4 MiB and 16 MiB). Peak throughput reaches
    **32,378 MB/s** on `json-1m` 64K linked frames (`1.235x` liblz4), **31,513 MB/s** on
    `json-1m` blocks (`1.250x`), and **29,452–30,057 MB/s** on `json-4m` (`1.506x` block,
    `1.423x` frame). Every 16 MiB row recovered +10% to +22% (from `0.799–0.911` in
    Round 1 to `0.961–1.000` in Round 2).
  - *Fast compression and level-1 frames* (30 rows): **0 wins, 18 ties, 12 losses**
    (`0.922` to `1.010`; Round 1: 0 wins, 6 ties, 24 losses). Fast block compression
    specifically jumped from `0W / 3T / 12L` to **`0W / 13T / 2L`** (`0.922` to `1.010`,
    with `src-64k` at `1.009` and `json-1m` at `1.010`), and level-1 frames now run
    against a reused `LZ4F_cctx` (`LZ4F_compressFrame_usingCDict`).
  - *LZ4-HC and level-9 frames* (57 rows): **3 wins, 4 ties, 50 losses** (`0.838` to
    `1.070`; Round 1: 0 wins, 3 ties, 54 losses), adding wins on `mixed-64k` HC 3
    (`1.070`), `bin-64k` HC 9 (`1.057`), and `bin-64k` L9 frames (`1.067`), plus +2% to
    +5% gains across HC 3/9/12 at 1–16 MiB.
- **Against lz4_flex 0.14.2 (safe): 76 wins, 9 ties, 5 losses** over 90 rows (Round 1:
  68 wins, 17 ties, 5 losses), even after fixing the Rust frame-compression shim to write
  directly into the caller buffer via `std::io::Cursor::new` instead of allocating a
  per-call `Vec<u8>`. Decompression: **57 wins, 3 ties, 0 losses** (`0.992` to `2.576`).
  Compression: **19 wins, 6 ties, 5 losses** (`0.894` to `1.260`; all 5 losses at 64 KiB
  where `lz4_flex`'s own parser compresses slightly less).
- **Against lz4_flex 0.14.2 (unsafe): 55 wins, 26 ties, 9 losses** over 90 rows (Round 1:
  58 wins, 15 ties, 17 losses — losses cut nearly in half). Decompression: **51 wins, 9
  ties, 0 losses** (`0.974` to `2.198`). Compression: **4 wins, 17 ties, 9 losses**
  (`0.787` to `1.179`, with zero block-compression losses at 1–16 MiB).
- **WebAssembly (`node --no-maglev`), `clever wasm --direct` against the LLVM route:**
  faster on **4** rows, a tie on **4**, slower on **32** (same tally as Round 1, with
  large absolute speedups on both builds: `dist/clever_lz4.wasm` now emits **105** `v128`
  SIMD128 instructions vs 40 in Round 1; `--direct` `json-1m` decompression jumped from
  `9,920` to **16,666 MB/s** (+68%), `json-64k` from `7,047` to **9,736 MB/s** (+38%,
  `1.064x` vs LLVM), and LLVM `json-1m` from `19,067` to **22,638 MB/s** (+19%)).

**What changed in Round 2 (root causes & fixes).**

- **4–16 MiB decompression cliff root-caused and eliminated (`src/block_dec.clvr`,
  `src/frame.clvr`):** Hardware profiling and size sweeps showed Clever (and `lz4_flex`)
  dropped smoothly from 1 MiB to 4 MiB while `liblz4` stayed flat. Apple M5's TAGE branch
  predictor memorized `decShort`'s combined `ll == 15 || mc == 15` exit at 64 KiB–1 MiB
  (<100K sequences) but overflowed at 4–16 MiB (210K–1M+ sequences), where the exit,
  token reload, `seqSlow` call, and 32-byte-only wild-copy cost 4.3x more samples at the
  loop exit. Replacing `decShort`/`seqSlow` with a single unified `decFast` loop using
  separate `ll < 15` / `mc < 15` branches and 64-byte SIMD copies (`wildLits64`,
  `wildMatchFast`), together with cache-hot per-block incremental XXH32 hashing in
  `src/frame.clvr`, eliminated all 20 decompression losses at 4–16 MiB (+10% to +22% at
  16 MiB) and raised peak throughput from 27.3 to **32.4 GB/s**.
- **Fast compression (`src/block_enc.clvr`, `src/frame_enc.clvr`):** Specialized `FastTable`
  for `base == 0` (`Fast16`/`Fast32`) vs non-zero prefix (`Fast16P`/`Fast32P`), peeled
  iteration 0 with a `U32` skip counter (eliminating the inner step guard), matched
  `liblz4`'s compare-first probe order, simplified `countEqual` to a single loop bound
  check (`room - 8`), and added unconditional 16-byte SIMD literal copies for `ll < 15`.
  Fast block compression moved from `0W / 3T / 12L` to `0W / 13T / 2L` vs `liblz4`, and
  flipped 1–16 MiB `lz4_flex` rows to consistent wins.
- **LZ4-HC (`src/hc_enc.clvr`):** Changed `hcReset` to zero only the 128 KiB `hashTable`
  (sound because every valid head `>= HC_IDX0 = 65536` was inserted along with its
  `chainTable` slot and chain diffs are capped at `65535 < 65536`; verified with dirty
  workspaces in `fcheck -w`), split forward-only `wider0` from backward `searchBack` and
  moved rare repeated-byte pattern loops out of line (`wider0Rep`/`searchBackRep`),
  replaced the 6-instruction repeated-byte check with single-instruction `ror #8`,
  hoisted `hcStep(ws, mi +% chainPos)` in `hcOptimal` (eliminating 6 dead checks per
  candidate), and used 16-byte SIMD literal copies in `putSequence`.
- **Fairness & safety hardening:** Fixed three benchmark harness issues before the Round 2
  run: (1) `bench/rust/src/lib.rs` now writes frame output directly into the caller slice
  with `std::io::Cursor::new` (no per-call `Vec` allocation + copy); (2) `bench/c/bench.c`
  reuses `LZ4F_cctx` via `LZ4F_compressFrame_usingCDict(..., NULL, &p)`; (3) `bench/c/bench.c`
  performs full byte-exact `memcmp` verification on every implementation before timing;
  and Node runs with `--no-maglev`. On the library itself, all 14 public exports are now
  `@noabort(strict)` (the 3 heap-allocating wrappers were removed and all 5 size queries
  annotated), leaving **0 trap sites** on C and Wasm, **0 trap lines** in
  `dist/clever_lz4.c`, and **0 reachable or unreachable trap checks** (`tools/wasm_traps.py`)
  in both `dist/clever_lz4.wasm` and the LLVM Wasm build.

## Where Clever is still behind

- **LZ4-HC & multi-block L1 frames vs liblz4 (typically `0.88` to `0.95`).** Because every
  output byte must match `liblz4 1.11.1` identically, the hash function, table updates,
  and parse decisions are fixed. In the HC candidate loops, `@noabort(strict)` still
  requires checking `mi < ipIndex` and `longest < maxLength` in the loop header to prove
  `src.loadLe16(mp + longest - 1)` in bounds without `--use-proofs` invariants.
- **WebAssembly `--direct`.** Clever's verified direct emitter now emits 105 `v128`
  instructions (up from 40), closing the gap on 64 KiB and 1 MiB decompression, but still
  lacks LLVM's full scalar register allocation and scheduling in the compressor search
  loops (`0.63` to `0.88` of the LLVM route).

## Method

- **Implementations.** Clever: `dist/clever_lz4.c` (`clever c --require-noabort` with
  `CLEVER_TV=strict`) compiled with clang `-O3 -mcpu=native`. liblz4 1.11.1 built from
  its pinned release source with the same flags (`bench/liblz4.sh`), reusing `LZ4F_cctx`
  via `LZ4F_compressFrame_usingCDict` for frame compression. lz4_flex 0.14.2 twice
  (`bench/rust/build.sh`): safe default and unsafe fastest mode, `--release`,
  `-C target-cpu=native`, LTO, one codegen unit, writing directly into the caller's
  output buffer via `Cursor::new` through a thin C shim. All in one process
  (`bench/c/bench.c`), on the same buffers.
- **Workloads.** `dec`: one block of each input (liblz4 fast accel 1 and LZ4-HC level 9)
  decoded into an exact-size buffer. `fdec`: frames from `LZ4F_compressFrame` defaults
  (64 KiB linked blocks) and `lz4` CLI settings (4 MiB independent blocks with content
  checksum). `fast`: block compression at acceleration 1. `fenc`: frame compression,
  64 KiB linked blocks, levels 1 and 9. `hc`: LZ4-HC block compression at levels 3, 9,
  and 12 (12 up to 4 MiB). Clever's blocks and frames match liblz4 byte for byte, and
  every implementation's decoded/round-tripped output is checked with `memcmp` before
  timing.
- **Measure.** 15 paired alternating rounds (`bench/run.sh`, 80 ms per implementation per
  round in Round 2; order rotates every round) under the host lock (`tools/heavy.sh`). A
  ratio is the median over rounds of other's time / Clever's time (**above 1 Clever is
  faster**; >1.05 win, <0.95 loss, in between tie). Throughput is uncompressed MB/s.
- **Wasm.** `bench/wasm/bench.mjs` under `node --no-maglev`: `clever wasm --direct` vs
  `clever wasm` (LLVM, `-msimd128`), both built with `--require-noabort` and verified
  0-trap via `tools/wasm_traps.py`, on 64 KiB and 1 MiB inputs, 15 paired rounds.
- **Host.** Apple M5 Max, one thread at user-interactive QoS, under `tools/heavy.sh`.
- **Corpus** (`bench/corpus.py`, local pinned inputs): `src`, `json` (up to 4 MiB),
  `bin`, `mixed`, cut to 64 KiB, 1 MiB, 4 MiB, and 16 MiB.

## Results

### decompress block (fast)

| input | Clever MB/s | liblz4 MB/s | liblz4 / Clever | lz4_flex MB/s | lz4_flex / Clever | lz4_flex-unsafe MB/s | lz4_flex-unsafe / Clever | |
|---|---:|---:|---|---:|---|---:|---|---|
| bin-64k | 6,726 | 6,515 | **1.030** (tie) | 6,450 | **1.043** (tie) | 6,894 | **0.974** (tie) | ratio 2.161 |
| json-64k | 16,033 | 13,831 | **1.162** (win) | 11,195 | **1.431** (win) | 12,603 | **1.271** (win) | ratio 3.294 |
| mixed-64k | 6,596 | 6,284 | **1.051** (win) | 6,107 | **1.078** (win) | 6,329 | **1.043** (tie) | ratio 2.012 |
| src-64k | 4,998 | 4,967 | **1.006** (tie) | 4,939 | **1.013** (tie) | 5,101 | **0.979** (tie) | ratio 2.167 |
| bin-1m | 7,334 | 6,780 | **1.081** (win) | 6,349 | **1.152** (win) | 7,078 | **1.037** (tie) | ratio 2.447 |
| json-1m | 31,513 | 25,459 | **1.250** (win) | 19,727 | **1.603** (win) | 21,502 | **1.470** (win) | ratio 2.823 |
| mixed-1m | 9,366 | 8,533 | **1.100** (win) | 7,809 | **1.199** (win) | 8,392 | **1.116** (win) | ratio 2.341 |
| src-1m | 5,738 | 5,688 | **1.005** (tie) | 5,539 | **1.056** (win) | 5,557 | **1.047** (tie) | ratio 2.377 |
| bin-4m | 6,548 | 6,413 | **1.016** (tie) | 5,018 | **1.299** (win) | 5,469 | **1.197** (win) | ratio 2.469 |
| json-4m | 29,452 | 19,563 | **1.506** (win) | 13,620 | **2.170** (win) | 17,679 | **1.656** (win) | ratio 2.265 |
| mixed-4m | 7,894 | 7,610 | **1.038** (tie) | 5,694 | **1.390** (win) | 6,234 | **1.264** (win) | ratio 2.338 |
| src-4m | 5,478 | 5,626 | **0.975** (tie) | 4,740 | **1.163** (win) | 4,942 | **1.112** (win) | ratio 2.477 |
| bin-16m | 6,042 | 6,173 | **0.976** (tie) | 4,678 | **1.288** (win) | 4,943 | **1.220** (win) | ratio 2.211 |
| mixed-16m | 7,242 | 7,372 | **0.982** (tie) | 5,374 | **1.355** (win) | 5,672 | **1.280** (win) | ratio 2.238 |
| src-16m | 6,275 | 6,494 | **0.966** (tie) | 5,085 | **1.236** (win) | 5,198 | **1.208** (win) | ratio 2.600 |

### decompress block (HC 9)

| input | Clever MB/s | liblz4 MB/s | liblz4 / Clever | lz4_flex MB/s | lz4_flex / Clever | lz4_flex-unsafe MB/s | lz4_flex-unsafe / Clever | |
|---|---:|---:|---|---:|---|---:|---|---|
| bin-64k | 8,239 | 7,775 | **1.059** (win) | 7,781 | **1.056** (win) | 8,159 | **1.003** (tie) | ratio 2.478 |
| json-64k | 17,647 | 15,217 | **1.159** (win) | 12,807 | **1.379** (win) | 14,260 | **1.242** (win) | ratio 3.683 |
| mixed-64k | 7,651 | 7,292 | **1.048** (tie) | 7,201 | **1.062** (win) | 6,775 | **1.128** (win) | ratio 2.286 |
| src-64k | 6,220 | 5,937 | **1.050** (tie) | 6,216 | **0.992** (tie) | 5,968 | **1.038** (tie) | ratio 2.641 |
| bin-1m | 7,315 | 6,812 | **1.076** (win) | 6,585 | **1.118** (win) | 7,200 | **1.018** (tie) | ratio 3.143 |
| json-1m | 10,341 | 9,396 | **1.100** (win) | 8,554 | **1.205** (win) | 9,025 | **1.145** (win) | ratio 3.419 |
| mixed-1m | 7,882 | 7,277 | **1.083** (win) | 6,563 | **1.208** (win) | 7,337 | **1.066** (win) | ratio 2.955 |
| src-1m | 5,842 | 5,778 | **1.026** (tie) | 5,514 | **1.062** (win) | 5,612 | **1.039** (tie) | ratio 3.201 |
| bin-4m | 6,709 | 6,566 | **1.020** (tie) | 5,079 | **1.320** (win) | 5,523 | **1.213** (win) | ratio 3.212 |
| json-4m | 7,518 | 7,132 | **1.053** (win) | 6,082 | **1.239** (win) | 6,732 | **1.117** (win) | ratio 2.806 |
| mixed-4m | 6,951 | 6,772 | **1.028** (tie) | 5,139 | **1.363** (win) | 5,603 | **1.240** (win) | ratio 2.989 |
| src-4m | 5,470 | 5,567 | **0.983** (tie) | 4,542 | **1.212** (win) | 4,762 | **1.166** (win) | ratio 3.372 |
| bin-16m | 6,147 | 6,161 | **1.000** (tie) | 4,767 | **1.292** (win) | 4,982 | **1.241** (win) | ratio 2.915 |
| mixed-16m | 6,329 | 6,355 | **0.998** (tie) | 4,732 | **1.338** (win) | 5,009 | **1.272** (win) | ratio 2.859 |
| src-16m | 6,016 | 6,160 | **0.976** (tie) | 4,937 | **1.220** (win) | 4,943 | **1.218** (win) | ratio 3.635 |

### decompress frame (64K linked)

| input | Clever MB/s | liblz4 MB/s | liblz4 / Clever | lz4_flex MB/s | lz4_flex / Clever | lz4_flex-unsafe MB/s | lz4_flex-unsafe / Clever | |
|---|---:|---:|---|---:|---|---:|---|---|
| bin-64k | 6,753 | 6,550 | **1.033** (tie) | 5,292 | **1.278** (win) | 5,596 | **1.210** (win) | ratio 2.160 |
| json-64k | 15,929 | 13,765 | **1.157** (win) | 8,311 | **1.915** (win) | 9,112 | **1.747** (win) | ratio 3.291 |
| mixed-64k | 6,616 | 6,317 | **1.047** (tie) | 5,025 | **1.316** (win) | 5,184 | **1.277** (win) | ratio 2.011 |
| src-64k | 5,005 | 4,979 | **1.005** (tie) | 4,239 | **1.182** (win) | 4,338 | **1.152** (win) | ratio 2.166 |
| bin-1m | 7,350 | 6,810 | **1.083** (win) | 5,962 | **1.237** (win) | 6,125 | **1.198** (win) | ratio 2.446 |
| json-1m | 32,378 | 26,137 | **1.235** (win) | 14,468 | **2.244** (win) | 15,533 | **2.086** (win) | ratio 2.821 |
| mixed-1m | 9,447 | 8,609 | **1.099** (win) | 6,986 | **1.361** (win) | 7,456 | **1.273** (win) | ratio 2.340 |
| src-1m | 5,947 | 5,875 | **1.008** (tie) | 5,101 | **1.164** (win) | 5,062 | **1.177** (win) | ratio 2.376 |
| bin-4m | 6,549 | 6,392 | **1.025** (tie) | 4,498 | **1.468** (win) | 4,521 | **1.448** (win) | ratio 2.468 |
| json-4m | 30,057 | 21,008 | **1.423** (win) | 11,589 | **2.576** (win) | 13,713 | **2.198** (win) | ratio 2.264 |
| mixed-4m | 8,049 | 7,807 | **1.032** (tie) | 5,307 | **1.518** (win) | 5,504 | **1.453** (win) | ratio 2.337 |
| src-4m | 5,535 | 5,693 | **0.971** (tie) | 4,264 | **1.298** (win) | 4,108 | **1.347** (win) | ratio 2.476 |
| bin-16m | 6,114 | 6,223 | **0.981** (tie) | 4,202 | **1.451** (win) | 4,247 | **1.437** (win) | ratio 2.210 |
| mixed-16m | 7,280 | 7,481 | **0.972** (tie) | 4,817 | **1.511** (win) | 4,934 | **1.474** (win) | ratio 2.237 |
| src-16m | 6,344 | 6,588 | **0.961** (tie) | 4,532 | **1.399** (win) | 4,405 | **1.442** (win) | ratio 2.593 |

### decompress frame (4M indep, xxh32)

| input | Clever MB/s | liblz4 MB/s | liblz4 / Clever | lz4_flex MB/s | lz4_flex / Clever | lz4_flex-unsafe MB/s | lz4_flex-unsafe / Clever | |
|---|---:|---:|---|---:|---|---:|---|---|
| bin-64k | 3,222 | 3,174 | **1.014** (tie) | 2,847 | **1.131** (win) | 2,927 | **1.100** (win) | ratio 2.160 |
| json-64k | 4,454 | 4,257 | **1.046** (tie) | 3,559 | **1.253** (win) | 3,701 | **1.205** (win) | ratio 3.291 |
| mixed-64k | 3,202 | 3,125 | **1.021** (tie) | 2,773 | **1.152** (win) | 2,815 | **1.136** (win) | ratio 2.011 |
| src-64k | 2,761 | 2,754 | **1.002** (tie) | 2,501 | **1.104** (win) | 2,554 | **1.085** (win) | ratio 2.166 |
| bin-1m | 3,353 | 3,237 | **1.034** (tie) | 2,881 | **1.160** (win) | 3,007 | **1.119** (win) | ratio 2.446 |
| json-1m | 5,197 | 4,974 | **1.045** (tie) | 4,144 | **1.253** (win) | 4,248 | **1.222** (win) | ratio 2.823 |
| mixed-1m | 3,728 | 3,596 | **1.038** (tie) | 3,113 | **1.202** (win) | 3,240 | **1.150** (win) | ratio 2.341 |
| src-1m | 3,027 | 3,011 | **1.006** (tie) | 2,714 | **1.115** (win) | 2,728 | **1.107** (win) | ratio 2.377 |
| bin-4m | 3,168 | 3,149 | **1.008** (tie) | 2,547 | **1.243** (win) | 2,669 | **1.185** (win) | ratio 2.469 |
| json-4m | 5,076 | 4,428 | **1.147** (win) | 3,715 | **1.368** (win) | 3,966 | **1.279** (win) | ratio 2.265 |
| mixed-4m | 3,463 | 3,420 | **1.011** (tie) | 2,739 | **1.264** (win) | 2,863 | **1.214** (win) | ratio 2.338 |
| src-4m | 2,917 | 2,964 | **0.983** (tie) | 2,523 | **1.153** (win) | 2,560 | **1.141** (win) | ratio 2.477 |
| bin-16m | 3,070 | 3,105 | **0.988** (tie) | 2,535 | **1.213** (win) | 2,610 | **1.176** (win) | ratio 2.210 |
| mixed-16m | 3,344 | 3,388 | **0.989** (tie) | 2,701 | **1.238** (win) | 2,776 | **1.205** (win) | ratio 2.236 |
| src-16m | 3,131 | 3,185 | **0.986** (tie) | 2,664 | **1.175** (win) | 2,678 | **1.170** (win) | ratio 2.598 |

### compress block (fast, accel 1)

| input | Clever MB/s | liblz4 MB/s | liblz4 / Clever | lz4_flex MB/s | lz4_flex / Clever | lz4_flex-unsafe MB/s | lz4_flex-unsafe / Clever | |
|---|---:|---:|---|---:|---|---:|---|---|
| bin-64k | 1,570 | 1,642 | **0.961** (tie) | 1,728 | **0.915** (loss) | 1,965 | **0.799** (loss) | ratio clever=liblz4 2.161 lz4_flex 2.102 |
| json-64k | 3,123 | 3,332 | **0.937** (loss) | 3,334 | **0.937** (loss) | 3,680 | **0.848** (loss) | ratio clever=liblz4 3.294 lz4_flex 3.162 |
| mixed-64k | 1,545 | 1,602 | **0.964** (tie) | 1,718 | **0.902** (loss) | 1,965 | **0.787** (loss) | ratio clever=liblz4 2.012 lz4_flex 1.957 |
| src-64k | 1,351 | 1,338 | **1.009** (tie) | 1,512 | **0.894** (loss) | 1,708 | **0.791** (loss) | ratio clever=liblz4 2.167 lz4_flex 2.099 |
| bin-1m | 971 | 999 | **0.969** (tie) | 913 | **1.062** (win) | 1,013 | **0.955** (tie) | ratio clever=liblz4 2.447 lz4_flex 2.426 |
| json-1m | 3,609 | 3,574 | **1.010** (tie) | 3,019 | **1.200** (win) | 3,225 | **1.117** (win) | ratio clever=liblz4 2.823 lz4_flex 2.798 |
| mixed-1m | 1,223 | 1,329 | **0.922** (loss) | 1,145 | **1.078** (win) | 1,244 | **0.984** (tie) | ratio clever=liblz4 2.341 lz4_flex 2.328 |
| src-1m | 806 | 839 | **0.958** (tie) | 773 | **1.046** (tie) | 832 | **0.965** (tie) | ratio clever=liblz4 2.377 lz4_flex 2.350 |
| bin-4m | 911 | 939 | **0.971** (tie) | 858 | **1.062** (win) | 947 | **0.962** (tie) | ratio clever=liblz4 2.469 lz4_flex 2.449 |
| json-4m | 3,131 | 3,285 | **0.954** (tie) | 2,486 | **1.260** (win) | 2,671 | **1.172** (win) | ratio clever=liblz4 2.265 lz4_flex 2.249 |
| mixed-4m | 1,116 | 1,146 | **0.975** (tie) | 1,013 | **1.103** (win) | 1,122 | **0.994** (tie) | ratio clever=liblz4 2.338 lz4_flex 2.322 |
| src-4m | 771 | 797 | **0.965** (tie) | 728 | **1.059** (win) | 794 | **0.970** (tie) | ratio clever=liblz4 2.477 lz4_flex 2.444 |
| bin-16m | 884 | 905 | **0.977** (tie) | 829 | **1.065** (win) | 920 | **0.960** (tie) | ratio clever=liblz4 2.211 lz4_flex 2.196 |
| mixed-16m | 1,120 | 1,155 | **0.969** (tie) | 1,021 | **1.097** (win) | 1,125 | **0.995** (tie) | ratio clever=liblz4 2.238 lz4_flex 2.226 |
| src-16m | 958 | 988 | **0.971** (tie) | 887 | **1.081** (win) | 971 | **0.986** (tie) | ratio clever=liblz4 2.600 lz4_flex 2.605 |

### compress frame (64K linked, L1)

| input | Clever MB/s | liblz4 MB/s | liblz4 / Clever | lz4_flex MB/s | lz4_flex / Clever | lz4_flex-unsafe MB/s | lz4_flex-unsafe / Clever | |
|---|---:|---:|---|---:|---|---:|---|---|
| bin-64k | 1,660 | 1,703 | **0.974** (tie) | 1,616 | **1.026** (tie) | 1,835 | **0.905** (loss) | sizes clever 30342 liblz4 30342 lz4_flex 31199 |
| json-64k | 3,313 | 3,431 | **0.966** (tie) | 2,988 | **1.108** (win) | 3,278 | **1.011** (tie) | sizes clever 19912 liblz4 19912 lz4_flex 20744 |
| mixed-64k | 1,589 | 1,657 | **0.959** (tie) | 1,600 | **0.992** (tie) | 1,812 | **0.877** (loss) | sizes clever 32591 liblz4 32591 lz4_flex 33505 |
| src-64k | 1,350 | 1,400 | **0.964** (tie) | 1,425 | **0.947** (loss) | 1,599 | **0.845** (loss) | sizes clever 30255 liblz4 30255 lz4_flex 31240 |
| bin-1m | 951 | 1,012 | **0.941** (loss) | 886 | **1.075** (win) | 976 | **0.980** (tie) | sizes clever 428768 liblz4 428768 lz4_flex 432152 |
| json-1m | 3,358 | 3,551 | **0.943** (loss) | 2,804 | **1.196** (win) | 2,985 | **1.122** (win) | sizes clever 371725 liblz4 371725 lz4_flex 374782 |
| mixed-1m | 1,217 | 1,288 | **0.949** (loss) | 1,104 | **1.105** (win) | 1,184 | **1.027** (tie) | sizes clever 448097 liblz4 448097 lz4_flex 450420 |
| src-1m | 818 | 862 | **0.947** (loss) | 748 | **1.076** (win) | 815 | **1.004** (tie) | sizes clever 441273 liblz4 441273 lz4_flex 446155 |
| bin-4m | 870 | 931 | **0.938** (loss) | 837 | **1.041** (tie) | 922 | **0.946** (loss) | sizes clever 1699734 liblz4 1699734 lz4_flex 1712564 |
| json-4m | 2,939 | 2,935 | **0.998** (tie) | 2,341 | **1.258** (win) | 2,492 | **1.179** (win) | sizes clever 1237317 liblz4 1237317 lz4_flex 1245465 |
| mixed-4m | 1,042 | 1,120 | **0.929** (loss) | 971 | **1.080** (win) | 1,057 | **0.979** (tie) | sizes clever 1794539 liblz4 1794539 lz4_flex 1806180 |
| src-4m | 747 | 795 | **0.940** (loss) | 716 | **1.041** (tie) | 779 | **0.956** (tie) | sizes clever 1694108 liblz4 1694108 lz4_flex 1715860 |
| bin-16m | 838 | 904 | **0.925** (loss) | 808 | **1.037** (tie) | 893 | **0.936** (loss) | sizes clever 7592408 liblz4 7592408 lz4_flex 7641226 |
| mixed-16m | 1,054 | 1,127 | **0.932** (loss) | 981 | **1.075** (win) | 1,080 | **0.974** (tie) | sizes clever 7499426 liblz4 7499426 lz4_flex 7539176 |
| src-16m | 914 | 963 | **0.949** (loss) | 864 | **1.054** (win) | 945 | **0.969** (tie) | sizes clever 6470512 liblz4 6470512 lz4_flex 6443873 |

### compress frame (64K linked, L9)

| input | Clever MB/s | liblz4 MB/s | liblz4 / Clever | |
|---|---:|---:|---|---|
| bin-64k | 181 | 169 | **1.067** (win) | sizes clever 26459 liblz4 26459 |
| json-64k | 265 | 313 | **0.838** (loss) | sizes clever 17808 liblz4 17808 |
| mixed-64k | 138 | 148 | **0.939** (loss) | sizes clever 28688 liblz4 28688 |
| src-64k | 135 | 138 | **0.987** (tie) | sizes clever 24827 liblz4 24827 |
| bin-1m | 83 | 88 | **0.939** (loss) | sizes clever 333757 liblz4 333757 |
| json-1m | 160 | 174 | **0.920** (loss) | sizes clever 306869 liblz4 306869 |
| mixed-1m | 102 | 112 | **0.909** (loss) | sizes clever 355045 liblz4 355045 |
| src-1m | 64 | 71 | **0.905** (loss) | sizes clever 327767 liblz4 327767 |
| bin-4m | 84 | 90 | **0.936** (loss) | sizes clever 1306395 liblz4 1306395 |
| json-4m | 132 | 143 | **0.922** (loss) | sizes clever 998698 liblz4 998698 |
| mixed-4m | 98 | 106 | **0.909** (loss) | sizes clever 1403797 liblz4 1403797 |
| src-4m | 62 | 68 | **0.912** (loss) | sizes clever 1244496 liblz4 1244496 |
| bin-16m | 76 | 81 | **0.936** (loss) | sizes clever 5758252 liblz4 5758252 |
| mixed-16m | 96 | 105 | **0.911** (loss) | sizes clever 5871368 liblz4 5871368 |
| src-16m | 75 | 82 | **0.913** (loss) | sizes clever 4618824 liblz4 4618824 |

### compress block (HC 3)

| input | Clever MB/s | liblz4 MB/s | liblz4 / Clever | |
|---|---:|---:|---|---|
| bin-64k | 490 | 506 | **0.951** (tie) | ratio 2.446 |
| json-64k | 673 | 753 | **0.903** (loss) | ratio 3.630 |
| mixed-64k | 412 | 386 | **1.070** (win) | ratio 2.261 |
| src-64k | 405 | 393 | **1.018** (tie) | ratio 2.595 |
| bin-1m | 198 | 217 | **0.914** (loss) | ratio 3.038 |
| json-1m | 259 | 291 | **0.892** (loss) | ratio 3.398 |
| mixed-1m | 195 | 213 | **0.914** (loss) | ratio 2.905 |
| src-1m | 187 | 203 | **0.915** (loss) | ratio 3.089 |
| bin-4m | 198 | 217 | **0.910** (loss) | ratio 3.103 |
| json-4m | 197 | 216 | **0.912** (loss) | ratio 2.787 |
| mixed-4m | 192 | 209 | **0.922** (loss) | ratio 2.931 |
| src-4m | 191 | 208 | **0.919** (loss) | ratio 3.241 |
| bin-16m | 181 | 198 | **0.917** (loss) | ratio 2.821 |
| mixed-16m | 185 | 201 | **0.917** (loss) | ratio 2.806 |
| src-16m | 210 | 230 | **0.913** (loss) | ratio 3.510 |

### compress block (HC 9)

| input | Clever MB/s | liblz4 MB/s | liblz4 / Clever | |
|---|---:|---:|---|---|
| bin-64k | 178 | 168 | **1.057** (win) | ratio 2.478 |
| json-64k | 259 | 302 | **0.859** (loss) | ratio 3.683 |
| mixed-64k | 137 | 152 | **0.883** (loss) | ratio 2.286 |
| src-64k | 136 | 143 | **0.969** (tie) | ratio 2.641 |
| bin-1m | 83 | 88 | **0.944** (loss) | ratio 3.143 |
| json-1m | 160 | 174 | **0.924** (loss) | ratio 3.419 |
| mixed-1m | 101 | 111 | **0.915** (loss) | ratio 2.955 |
| src-1m | 63 | 69 | **0.910** (loss) | ratio 3.201 |
| bin-4m | 85 | 90 | **0.946** (loss) | ratio 3.212 |
| json-4m | 133 | 144 | **0.927** (loss) | ratio 2.806 |
| mixed-4m | 100 | 110 | **0.912** (loss) | ratio 2.989 |
| src-4m | 62 | 68 | **0.915** (loss) | ratio 3.372 |
| bin-16m | 77 | 82 | **0.944** (loss) | ratio 2.915 |
| mixed-16m | 98 | 107 | **0.917** (loss) | ratio 2.859 |
| src-16m | 76 | 82 | **0.919** (loss) | ratio 3.635 |

### compress block (HC 12)

| input | Clever MB/s | liblz4 MB/s | liblz4 / Clever | |
|---|---:|---:|---|---|
| bin-64k | 48 | 54 | **0.901** (loss) | ratio 2.481 |
| json-64k | 76 | 85 | **0.886** (loss) | ratio 3.696 |
| mixed-64k | 52 | 61 | **0.843** (loss) | ratio 2.290 |
| src-64k | 52 | 59 | **0.888** (loss) | ratio 2.654 |
| bin-1m | 36 | 39 | **0.916** (loss) | ratio 3.159 |
| json-1m | 62 | 68 | **0.907** (loss) | ratio 3.423 |
| mixed-1m | 45 | 51 | **0.874** (loss) | ratio 2.964 |
| src-1m | 33 | 37 | **0.890** (loss) | ratio 3.228 |
| bin-4m | 35 | 39 | **0.915** (loss) | ratio 3.229 |
| json-4m | 58 | 64 | **0.905** (loss) | ratio 2.809 |
| mixed-4m | 45 | 51 | **0.877** (loss) | ratio 3.000 |
| src-4m | 32 | 36 | **0.889** (loss) | ratio 3.404 |

Against liblz4: 21 wins, 64 ties, 62 losses (other / Clever time above 1.05, within 5%, below 0.95).  
Against lz4_flex: 76 wins, 9 ties, 5 losses (other / Clever time above 1.05, within 5%, below 0.95).  
Against lz4_flex-unsafe: 55 wins, 26 ties, 9 losses (other / Clever time above 1.05, within 5%, below 0.95).

## WebAssembly

`clever wasm --direct` against `clever wasm` (LLVM) in Node 24 (`--no-maglev`): block
decompression, block compression at acceleration 1 and HC level 9, frame decompression
and compression (64 KiB linked blocks with content checksum, level 1). The ratio is the
LLVM route's time over the direct emitter's (above 1: `--direct` faster).

| workload | input |LLVM route MB/s | --direct MB/s | LLVM / --direct |
|---|---|---:|---:|---|
| decompress block (accel 1) | src-64k | 3,562 | 3,737 | **1.049** (tie) |
| compress block (accel 1) | src-64k | 789 | 696 | **0.884** (LLVM faster) |
| compress block (HC 9) | src-64k | 92 | 65 | **0.707** (LLVM faster) |
| decompress frame (64K linked) | src-64k | 2,791 | 2,892 | **1.033** (tie) |
| compress frame (64K linked, 1) | src-64k | 740 | 647 | **0.878** (LLVM faster) |
| decompress block (accel 1) | json-64k | 9,050 | 9,736 | **1.064** (--direct faster) |
| compress block (accel 1) | json-64k | 2,036 | 1,580 | **0.775** (LLVM faster) |
| compress block (HC 9) | json-64k | 195 | 128 | **0.653** (LLVM faster) |
| decompress frame (64K linked) | json-64k | 5,342 | 5,590 | **1.052** (--direct faster) |
| compress frame (64K linked, 1) | json-64k | 1,744 | 1,379 | **0.796** (LLVM faster) |
| decompress block (accel 1) | bin-64k | 5,068 | 4,711 | **0.930** (LLVM faster) |
| compress block (accel 1) | bin-64k | 972 | 800 | **0.829** (LLVM faster) |
| compress block (HC 9) | bin-64k | 121 | 79 | **0.651** (LLVM faster) |
| decompress frame (64K linked) | bin-64k | 3,662 | 3,576 | **0.975** (tie) |
| compress frame (64K linked, 1) | bin-64k | 911 | 768 | **0.843** (LLVM faster) |
| decompress block (accel 1) | mixed-64k | 4,243 | 4,790 | **1.128** (--direct faster) |
| compress block (accel 1) | mixed-64k | 954 | 787 | **0.823** (LLVM faster) |
| compress block (HC 9) | mixed-64k | 104 | 70 | **0.672** (LLVM faster) |
| decompress frame (64K linked) | mixed-64k | 3,202 | 3,513 | **1.097** (--direct faster) |
| compress frame (64K linked, 1) | mixed-64k | 887 | 741 | **0.836** (LLVM faster) |
| decompress block (accel 1) | src-1m | 4,562 | 4,259 | **0.934** (LLVM faster) |
| compress block (accel 1) | src-1m | 591 | 510 | **0.860** (LLVM faster) |
| compress block (HC 9) | src-1m | 47 | 38 | **0.812** (LLVM faster) |
| decompress frame (64K linked) | src-1m | 3,380 | 3,220 | **0.952** (tie) |
| compress frame (64K linked, 1) | src-1m | 554 | 466 | **0.845** (LLVM faster) |
| decompress block (accel 1) | json-1m | 22,638 | 16,666 | **0.741** (LLVM faster) |
| compress block (accel 1) | json-1m | 2,758 | 1,746 | **0.634** (LLVM faster) |
| compress block (HC 9) | json-1m | 137 | 103 | **0.750** (LLVM faster) |
| decompress frame (64K linked) | json-1m | 8,281 | 7,344 | **0.886** (LLVM faster) |
| compress frame (64K linked, 1) | json-1m | 2,159 | 1,422 | **0.659** (LLVM faster) |
| decompress block (accel 1) | bin-1m | 6,341 | 5,106 | **0.801** (LLVM faster) |
| compress block (accel 1) | bin-1m | 712 | 598 | **0.836** (LLVM faster) |
| compress block (HC 9) | bin-1m | 62 | 49 | **0.786** (LLVM faster) |
| decompress frame (64K linked) | bin-1m | 4,257 | 3,674 | **0.863** (LLVM faster) |
| compress frame (64K linked, 1) | bin-1m | 671 | 544 | **0.822** (LLVM faster) |
| decompress block (accel 1) | mixed-1m | 7,462 | 6,430 | **0.865** (LLVM faster) |
| compress block (accel 1) | mixed-1m | 940 | 736 | **0.794** (LLVM faster) |
| compress block (HC 9) | mixed-1m | 81 | 63 | **0.777** (LLVM faster) |
| decompress frame (64K linked) | mixed-1m | 4,694 | 4,289 | **0.914** (LLVM faster) |
| compress frame (64K linked, 1) | mixed-1m | 856 | 667 | **0.777** (LLVM faster) |

--direct against the LLVM route: faster on 4, a tie on 4, slower on 32.
