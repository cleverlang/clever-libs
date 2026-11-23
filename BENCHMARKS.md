# Benchmarks

clever-lz4 against liblz4 1.11.1 (built from source with the same `-O3 -mcpu=native`) and
lz4_flex 0.14.2 (its safe default and its unsafe fastest mode), in process, on one
machine; and its two WebAssembly builds against each other in Node. The code is commit
`cd9c49c` (`dist/clever_lz4.c` sha256 `238198617b5128af`), after the full gate passed on
it. The raw logs are `bench/results/2026-11-23-native.txt` and `-wasm.txt`; `bench/run.sh`
reproduces them and `bench/report.py` makes these tables.

**Summary.** A ratio is the other implementation's time over Clever's, the median of 15
paired rounds: above 1 Clever is faster; above 1.05 a win, below 0.95 a loss, in between
a tie.

- **Against liblz4: 30 wins, 19 ties, 98 losses** over 147 rows.
  - *Decompression* (60 rows): 30 wins, 10 ties, 20 losses. At 64 KiB and 1 MiB every
    row is a win or a tie, 1.01 to 1.24 (26 wins, 6 ties). At 4 MiB the rows split, 0.88
    to 1.22 (4 wins, 4 ties, 8 losses). At
    16 MiB every row is a loss: 0.81 to 0.88 for blocks, 0.80 to 0.83 for 64 KiB-block
    frames, 0.90 to 0.91 for the CLI's frames. The cause of that last effect is not found (below).
  - *Fast compression and level-1 frames* (30 rows): no win, 6 ties, 24 losses, 0.91 to
    1.05.
  - *LZ4-HC* (42 block rows at levels 3, 9, 12 and 15 level-9 frame rows): no win, 3
    ties, 54 losses, 0.85 to 0.99; typically 0.87 to 0.92.
- **Against lz4_flex 0.14.2 (safe): 68 wins, 17 ties, 5 losses** over 90 rows. Every
  decompression row is a win but one tie (1.05 to 1.95). Compression: 9 wins, 16 ties,
  5 losses, all at 64 KiB (0.85 to 0.93), where lz4_flex's own parser is faster and
  compresses a little less (it does not make liblz4's bytes; its sizes are in the
  tables).
- **Against lz4_flex in its unsafe mode: 58 wins, 15 ties, 17 losses.** Decompression: 54
  wins, 6 ties, no loss (0.99 to 1.77). Compression: 4 wins, 9 ties, 17 losses (0.75 to
  1.21; at 64 KiB 0.75 to 1.00).
- **WebAssembly, `clever wasm --direct` against the LLVM route: faster on 4 rows, a tie
  on 4, slower on 32.** The direct emitter wins block and frame decompression on the
  64 KiB src and mixed inputs (1.13 to 1.21) and ties on bin; it loses every compression
  row (0.65 to 0.85), decompression of json at 64 KiB (0.86, 0.92) and every
  decompression at 1 MiB (0.52 to 0.99; 0.52 on json, where the LLVM route's vector
  copies run at 19 GB/s).

**What changed in this round, measured.** In paired runs on 1 MiB inputs against the
previous commit (`5c96e51`; 3 rounds each, the same harness): LZ4-HC level 3 went from
0.67-0.71 of liblz4 to 0.88-0.91, level 9 from 0.68-0.73 to 0.90-0.92, level 12 from
0.84-0.86 to 0.88-0.89 (one search per parser setting, a tighter insertion loop); the
fast compressor from 0.82-0.89 to 0.92-1.01 (liblz4's search loop shape, 8-byte literal
copies). The frame encoder at levels 3..12 with linked blocks now gives
`LZ4F_compressFrame`'s bytes (it made frames 5 to 18 bytes per MiB larger); the gate
checks every frame it encodes against LZ4F, byte for byte.

## Where Clever is behind, and what was tried

- **Compression, against liblz4 (0.87 to 0.96 typically).** The bytes must be liblz4's,
  so the search, the table updates and the parse are fixed; the difference is code. In
  instructions per input byte on 1 MiB inputs the fast compressor runs 25 against
  liblz4's 20 (14.4 against 12.9 on json) and LZ4-HC level 9 235 against 196, but
  cycles differ less (5 to 14%): both are bound by the latency of the hash table and
  candidate loads. The extra instructions are checks the `@noabort` proof needs (a
  candidate's index below the position before its bytes are read; loop conditions that
  carry the bounds of `longest` and of the match search; the chain step's spills in the
  candidate loop). Rewrites that would drop those checks without the prover's help do not
  compile under `--require-noabort` (tried: unsigned range tricks such as
  `mi -% lowest < span`, a counter tracking `room - k`, wrapping arithmetic for a match's
  end), and loop `invariant`s would need `--use-proofs` in the build, which this project
  does not use. Also tried and measured as no better or worse: calling the HC search out
  of line from the hash-chain loop (more instructions), moving the pattern analysis out
  of line (level 9: 0.91 to 0.87), writing a sequence's token once (no change).
- **Decompression of large outputs, against liblz4 (0.80 to 0.91 at 16 MiB).** Clever is
  faster at 64 KiB and 1 MiB on every input, but its time per byte rises from 1 to 4 MiB
  of output (0.59 to 0.87 cycles per byte on src) while liblz4's stays flat (0.76), with
  fewer instructions per byte than liblz4 throughout (2.9 against 3.1). Each 1 MiB quarter of the 4 MiB
  input, decoded alone, is a 9-20% win; the loss follows the size of the output buffer,
  not the data, and it is the same with 64 KiB frame blocks. Not the cause, by
  measurement: buffer aliasing (both decoders use the same buffers), and the width of the
  short-match copy, which decides how often the next loads straddle recent stores (24
  bytes, or liblz4's 18, instead of 32: slower at 1 MiB, 1-2% better at 4 MiB). Left
  open.
- **WebAssembly `--direct`.** Clever's verified direct emitter does not have LLVM's
  optimizer behind it (its module has 47 SIMD instructions where the LLVM route's,
  `-msimd128`, has 132); the gap shows in every compressor loop and in the decoder's wide
  copies at 1 MiB.

## Method

- **Implementations.** Clever: `dist/clever_lz4.c` (the drop-in file, `clever c` with
  `CLEVER_TV=strict` and `--require-noabort`) compiled with clang `-O3 -mcpu=native`.
  liblz4 1.11.1 built from its release source with the same flags (`bench/liblz4.sh`:
  the archive's SHA-256 is pinned; Homebrew's build of the same version is generic, so it
  is not the one measured). lz4_flex 0.14.2 twice (`bench/rust/build.sh`): its default
  mode (safe decoder and encoder) and its fastest mode (`safe-decode` and `safe-encode`
  off, unsafe code), `--release`, `-C target-cpu=native`, LTO, one codegen unit, through a
  thin C shim. All in one process (`bench/c/bench.c`), on the same buffers.
- **Workloads.** `dec`: one block of each input (liblz4's fast compressor at acceleration
  1, and LZ4-HC level 9) decoded into an exact-size buffer. `fdec`: frames of each input
  as `LZ4F_compressFrame` makes them with its defaults (64 KiB linked blocks), and as the
  `lz4` CLI does (4 MiB independent blocks with the content checksum). `fast`: block
  compression at acceleration 1. `fenc`: frame compression, 64 KiB linked blocks, levels 1
  and 9. `hc`: LZ4-HC block compression at levels 3, 9 and 12 (12 on inputs up to 4 MiB).
  Clever's blocks and frames are liblz4's byte for byte (checked before timing); lz4_flex
  compresses with its own parser, so its output sizes are printed beside its times.
- **Measure.** Every output is checked first. Then 15 rounds; in each the implementations
  take turns (the order rotates every round), each running back to back for about 150 ms
  of thread CPU time. A workload's time per implementation is the median over rounds of
  its mean time per call; a ratio is the median over rounds of other's time / Clever's
  time, so **above 1 Clever is faster**. Above 1.05 is a win, below 0.95 a loss, in
  between a tie. Throughput is uncompressed bytes per second.
- **Wasm.** `bench/wasm/bench.mjs`: `clever wasm --direct` against `clever wasm` (LLVM,
  `-msimd128`) in Node, the same exports on the 64 KiB and 1 MiB inputs, outputs compared
  between the two modules first; 15 rounds of about 150 ms each, alternating.
- **Host.** Apple M5 Max, one thread at user-interactive QoS. `bench/run.sh` builds
  everything, then runs each mode under the host lock (`tools/heavy.sh`), started once the
  1-minute load average was below 4.
- **Corpus** (`bench/corpus.py`, local sources at pinned versions, nothing downloaded):
  `src`, a tar of cleverlang's sources and docs at a pinned commit; `json`, its JSON test
  vectors (2.8 MB in all: no 16 MiB input); `bin`, the Lean toolchain's
  `libleanshared.dylib`; `mixed`, 16 KiB pieces of the three in turn. Each cut to 64 KiB,
  1 MiB, 4 MiB and 16 MiB.

## Results

### decompress block (fast)

| input | Clever MB/s | liblz4 MB/s | liblz4 / Clever | lz4_flex MB/s | lz4_flex / Clever | lz4_flex-unsafe MB/s | lz4_flex-unsafe / Clever | |
|---|---:|---:|---|---:|---|---:|---|---|
| bin-64k | 6,999 | 6,606 | **1.056** (win) | 6,575 | **1.062** (win) | 7,076 | **0.987** (tie) | ratio 2.161 |
| json-64k | 15,207 | 14,480 | **1.053** (win) | 11,678 | **1.301** (win) | 13,206 | **1.163** (win) | ratio 3.294 |
| mixed-64k | 6,919 | 6,459 | **1.075** (win) | 6,265 | **1.106** (win) | 6,593 | **1.056** (win) | ratio 2.012 |
| src-64k | 5,589 | 5,168 | **1.073** (win) | 5,139 | **1.085** (win) | 5,394 | **1.033** (tie) | ratio 2.167 |
| bin-1m | 8,192 | 6,879 | **1.193** (win) | 7,110 | **1.157** (win) | 7,485 | **1.098** (win) | ratio 2.447 |
| json-1m | 27,295 | 25,733 | **1.060** (win) | 20,296 | **1.353** (win) | 22,295 | **1.221** (win) | ratio 2.823 |
| mixed-1m | 10,292 | 8,657 | **1.188** (win) | 8,761 | **1.172** (win) | 8,974 | **1.150** (win) | ratio 2.341 |
| src-1m | 6,746 | 5,935 | **1.134** (win) | 5,862 | **1.145** (win) | 5,914 | **1.137** (win) | ratio 2.377 |
| bin-4m | 5,990 | 6,446 | **0.931** (loss) | 5,222 | **1.137** (win) | 5,581 | **1.063** (win) | ratio 2.469 |
| json-4m | 24,258 | 19,787 | **1.222** (win) | 17,256 | **1.392** (win) | 20,461 | **1.192** (win) | ratio 2.265 |
| mixed-4m | 7,090 | 7,849 | **0.903** (loss) | 6,136 | **1.167** (win) | 6,529 | **1.087** (win) | ratio 2.338 |
| src-4m | 5,340 | 5,771 | **0.929** (loss) | 5,013 | **1.069** (win) | 5,149 | **1.037** (tie) | ratio 2.477 |
| bin-16m | 5,139 | 6,272 | **0.819** (loss) | 4,745 | **1.081** (win) | 5,058 | **1.015** (tie) | ratio 2.211 |
| mixed-16m | 6,146 | 7,622 | **0.806** (loss) | 5,520 | **1.113** (win) | 5,807 | **1.054** (win) | ratio 2.238 |
| src-16m | 5,609 | 6,698 | **0.837** (loss) | 5,254 | **1.066** (win) | 5,418 | **1.037** (tie) | ratio 2.600 |

### decompress block (HC 9)

| input | Clever MB/s | liblz4 MB/s | liblz4 / Clever | lz4_flex MB/s | lz4_flex / Clever | lz4_flex-unsafe MB/s | lz4_flex-unsafe / Clever | |
|---|---:|---:|---|---:|---|---:|---|---|
| bin-64k | 8,609 | 7,979 | **1.079** (win) | 7,973 | **1.077** (win) | 8,404 | **1.022** (tie) | ratio 2.478 |
| json-64k | 16,786 | 15,333 | **1.091** (win) | 13,218 | **1.270** (win) | 14,660 | **1.147** (win) | ratio 3.683 |
| mixed-64k | 7,913 | 7,388 | **1.072** (win) | 7,293 | **1.085** (win) | 6,905 | **1.146** (win) | ratio 2.286 |
| src-64k | 6,882 | 6,238 | **1.103** (win) | 6,541 | **1.049** (tie) | 6,387 | **1.079** (win) | ratio 2.641 |
| bin-1m | 8,506 | 6,851 | **1.236** (win) | 7,174 | **1.182** (win) | 7,476 | **1.132** (win) | ratio 3.143 |
| json-1m | 10,856 | 9,516 | **1.140** (win) | 8,936 | **1.215** (win) | 9,499 | **1.144** (win) | ratio 3.419 |
| mixed-1m | 8,917 | 7,395 | **1.206** (win) | 7,528 | **1.182** (win) | 7,720 | **1.155** (win) | ratio 2.955 |
| src-1m | 6,832 | 5,915 | **1.167** (win) | 5,959 | **1.150** (win) | 5,905 | **1.159** (win) | ratio 3.201 |
| bin-4m | 6,703 | 6,627 | **1.010** (tie) | 5,455 | **1.231** (win) | 5,783 | **1.158** (win) | ratio 3.212 |
| json-4m | 7,921 | 7,289 | **1.089** (win) | 6,681 | **1.183** (win) | 7,117 | **1.113** (win) | ratio 2.806 |
| mixed-4m | 6,592 | 6,866 | **0.959** (tie) | 5,488 | **1.201** (win) | 5,727 | **1.158** (win) | ratio 2.989 |
| src-4m | 5,367 | 5,760 | **0.935** (loss) | 4,867 | **1.099** (win) | 4,926 | **1.080** (win) | ratio 3.372 |
| bin-16m | 5,510 | 6,238 | **0.882** (loss) | 4,867 | **1.133** (win) | 5,097 | **1.080** (win) | ratio 2.915 |
| mixed-16m | 5,500 | 6,486 | **0.851** (loss) | 4,833 | **1.141** (win) | 5,101 | **1.080** (win) | ratio 2.859 |
| src-16m | 5,466 | 6,324 | **0.860** (loss) | 5,056 | **1.080** (win) | 5,105 | **1.069** (win) | ratio 3.635 |

### decompress frame (64K linked)

| input | Clever MB/s | liblz4 MB/s | liblz4 / Clever | lz4_flex MB/s | lz4_flex / Clever | lz4_flex-unsafe MB/s | lz4_flex-unsafe / Clever | |
|---|---:|---:|---|---:|---|---:|---|---|
| bin-64k | 6,943 | 6,583 | **1.057** (win) | 5,359 | **1.302** (win) | 5,670 | **1.227** (win) | ratio 2.160 |
| json-64k | 14,902 | 13,719 | **1.085** (win) | 8,380 | **1.780** (win) | 9,166 | **1.631** (win) | ratio 3.291 |
| mixed-64k | 6,825 | 6,322 | **1.080** (win) | 5,070 | **1.346** (win) | 5,250 | **1.301** (win) | ratio 2.011 |
| src-64k | 5,383 | 5,000 | **1.075** (win) | 4,276 | **1.260** (win) | 4,448 | **1.214** (win) | ratio 2.166 |
| bin-1m | 8,168 | 6,833 | **1.190** (win) | 6,155 | **1.325** (win) | 6,321 | **1.288** (win) | ratio 2.446 |
| json-1m | 26,930 | 26,628 | **1.010** (tie) | 14,541 | **1.860** (win) | 15,706 | **1.715** (win) | ratio 2.821 |
| mixed-1m | 10,142 | 8,688 | **1.167** (win) | 7,283 | **1.389** (win) | 7,608 | **1.333** (win) | ratio 2.340 |
| src-1m | 6,701 | 5,873 | **1.139** (win) | 5,211 | **1.288** (win) | 5,176 | **1.293** (win) | ratio 2.376 |
| bin-4m | 5,903 | 6,421 | **0.918** (loss) | 4,494 | **1.313** (win) | 4,543 | **1.303** (win) | ratio 2.468 |
| json-4m | 24,830 | 21,893 | **1.126** (win) | 12,572 | **1.948** (win) | 13,943 | **1.771** (win) | ratio 2.264 |
| mixed-4m | 6,879 | 7,810 | **0.883** (loss) | 5,304 | **1.295** (win) | 5,478 | **1.280** (win) | ratio 2.337 |
| src-4m | 5,185 | 5,716 | **0.911** (loss) | 4,276 | **1.212** (win) | 4,078 | **1.268** (win) | ratio 2.476 |
| bin-16m | 5,140 | 6,265 | **0.822** (loss) | 4,213 | **1.221** (win) | 4,265 | **1.205** (win) | ratio 2.210 |
| mixed-16m | 6,002 | 7,505 | **0.799** (loss) | 4,863 | **1.235** (win) | 4,974 | **1.210** (win) | ratio 2.237 |
| src-16m | 5,510 | 6,634 | **0.830** (loss) | 4,541 | **1.214** (win) | 4,432 | **1.243** (win) | ratio 2.593 |

### decompress frame (4M indep, xxh32)

| input | Clever MB/s | liblz4 MB/s | liblz4 / Clever | lz4_flex MB/s | lz4_flex / Clever | lz4_flex-unsafe MB/s | lz4_flex-unsafe / Clever | |
|---|---:|---:|---|---:|---|---:|---|---|
| bin-64k | 3,289 | 3,214 | **1.027** (tie) | 2,893 | **1.144** (win) | 2,983 | **1.106** (win) | ratio 2.160 |
| json-64k | 4,422 | 4,321 | **1.021** (tie) | 3,637 | **1.226** (win) | 3,792 | **1.179** (win) | ratio 3.291 |
| mixed-64k | 3,267 | 3,145 | **1.040** (tie) | 2,808 | **1.166** (win) | 2,861 | **1.145** (win) | ratio 2.011 |
| src-64k | 2,905 | 2,799 | **1.041** (tie) | 2,541 | **1.145** (win) | 2,604 | **1.115** (win) | ratio 2.166 |
| bin-1m | 3,503 | 3,238 | **1.082** (win) | 3,017 | **1.161** (win) | 3,063 | **1.149** (win) | ratio 2.446 |
| json-1m | 5,096 | 5,020 | **1.016** (tie) | 4,210 | **1.208** (win) | 4,316 | **1.179** (win) | ratio 2.823 |
| mixed-1m | 3,859 | 3,600 | **1.070** (win) | 3,262 | **1.178** (win) | 3,326 | **1.161** (win) | ratio 2.341 |
| src-1m | 3,217 | 3,024 | **1.065** (win) | 2,793 | **1.152** (win) | 2,782 | **1.157** (win) | ratio 2.377 |
| bin-4m | 2,964 | 3,136 | **0.945** (loss) | 2,588 | **1.144** (win) | 2,656 | **1.113** (win) | ratio 2.469 |
| json-4m | 4,692 | 4,303 | **1.098** (win) | 3,704 | **1.268** (win) | 3,922 | **1.201** (win) | ratio 2.265 |
| mixed-4m | 3,269 | 3,429 | **0.953** (tie) | 2,806 | **1.164** (win) | 2,875 | **1.135** (win) | ratio 2.338 |
| src-4m | 2,828 | 2,964 | **0.952** (tie) | 2,550 | **1.107** (win) | 2,583 | **1.092** (win) | ratio 2.477 |
| bin-16m | 2,816 | 3,136 | **0.899** (loss) | 2,548 | **1.103** (win) | 2,622 | **1.071** (win) | ratio 2.210 |
| mixed-16m | 3,055 | 3,386 | **0.898** (loss) | 2,709 | **1.122** (win) | 2,798 | **1.089** (win) | ratio 2.236 |
| src-16m | 2,927 | 3,211 | **0.911** (loss) | 2,676 | **1.095** (win) | 2,707 | **1.083** (win) | ratio 2.598 |

### compress block (fast, accel 1)

| input | Clever MB/s | liblz4 MB/s | liblz4 / Clever | lz4_flex MB/s | lz4_flex / Clever | lz4_flex-unsafe MB/s | lz4_flex-unsafe / Clever | |
|---|---:|---:|---|---:|---|---:|---|---|
| bin-64k | 1,572 | 1,646 | **0.955** (tie) | 1,745 | **0.900** (loss) | 1,980 | **0.793** (loss) | ratio clever=liblz4 2.161 lz4_flex 2.102 |
| json-64k | 3,138 | 3,349 | **0.939** (loss) | 3,365 | **0.933** (loss) | 3,689 | **0.850** (loss) | ratio clever=liblz4 3.294 lz4_flex 3.162 |
| mixed-64k | 1,512 | 1,605 | **0.942** (loss) | 1,730 | **0.875** (loss) | 1,966 | **0.768** (loss) | ratio clever=liblz4 2.012 lz4_flex 1.957 |
| src-64k | 1,292 | 1,343 | **0.962** (tie) | 1,516 | **0.852** (loss) | 1,718 | **0.753** (loss) | ratio clever=liblz4 2.167 lz4_flex 2.099 |
| bin-1m | 951 | 1,030 | **0.923** (loss) | 944 | **1.013** (tie) | 1,046 | **0.912** (loss) | ratio clever=liblz4 2.447 lz4_flex 2.426 |
| json-1m | 3,658 | 3,605 | **1.014** (tie) | 3,021 | **1.208** (win) | 3,349 | **1.094** (win) | ratio clever=liblz4 2.823 lz4_flex 2.798 |
| mixed-1m | 1,236 | 1,347 | **0.907** (loss) | 1,182 | **1.042** (tie) | 1,302 | **0.957** (tie) | ratio clever=liblz4 2.341 lz4_flex 2.328 |
| src-1m | 796 | 852 | **0.926** (loss) | 782 | **1.020** (tie) | 861 | **0.928** (loss) | ratio clever=liblz4 2.377 lz4_flex 2.350 |
| bin-4m | 863 | 934 | **0.926** (loss) | 856 | **1.006** (tie) | 942 | **0.917** (loss) | ratio clever=liblz4 2.469 lz4_flex 2.449 |
| json-4m | 3,181 | 3,324 | **0.960** (tie) | 2,537 | **1.255** (win) | 2,836 | **1.124** (win) | ratio clever=liblz4 2.265 lz4_flex 2.249 |
| mixed-4m | 1,073 | 1,156 | **0.927** (loss) | 1,023 | **1.045** (tie) | 1,131 | **0.946** (loss) | ratio clever=liblz4 2.338 lz4_flex 2.322 |
| src-4m | 737 | 801 | **0.919** (loss) | 733 | **1.006** (tie) | 800 | **0.921** (loss) | ratio clever=liblz4 2.477 lz4_flex 2.444 |
| bin-16m | 832 | 899 | **0.929** (loss) | 822 | **1.012** (tie) | 913 | **0.916** (loss) | ratio clever=liblz4 2.211 lz4_flex 2.196 |
| mixed-16m | 1,059 | 1,143 | **0.927** (loss) | 1,012 | **1.045** (tie) | 1,113 | **0.953** (tie) | ratio clever=liblz4 2.238 lz4_flex 2.226 |
| src-16m | 910 | 986 | **0.921** (loss) | 893 | **1.021** (tie) | 973 | **0.936** (loss) | ratio clever=liblz4 2.600 lz4_flex 2.605 |

### compress frame (64K linked, L1)

| input | Clever MB/s | liblz4 MB/s | liblz4 / Clever | lz4_flex MB/s | lz4_flex / Clever | lz4_flex-unsafe MB/s | lz4_flex-unsafe / Clever | |
|---|---:|---:|---|---:|---|---:|---|---|
| bin-64k | 1,579 | 1,712 | **0.922** (loss) | 1,598 | **0.986** (tie) | 1,798 | **0.878** (loss) | sizes clever 30342 liblz4 30342 lz4_flex 31199 |
| json-64k | 3,156 | 3,440 | **0.917** (loss) | 2,933 | **1.079** (win) | 3,173 | **0.996** (tie) | sizes clever 19912 liblz4 19912 lz4_flex 20744 |
| mixed-64k | 1,512 | 1,669 | **0.908** (loss) | 1,582 | **0.959** (tie) | 1,786 | **0.848** (loss) | sizes clever 32591 liblz4 32591 lz4_flex 33505 |
| src-64k | 1,298 | 1,407 | **0.922** (loss) | 1,409 | **0.921** (loss) | 1,575 | **0.824** (loss) | sizes clever 30255 liblz4 30255 lz4_flex 31240 |
| bin-1m | 971 | 1,025 | **0.939** (loss) | 937 | **1.034** (tie) | 1,015 | **0.952** (tie) | sizes clever 428768 liblz4 428768 lz4_flex 432152 |
| json-1m | 3,534 | 3,590 | **0.982** (tie) | 2,771 | **1.268** (win) | 3,025 | **1.167** (win) | sizes clever 371725 liblz4 371725 lz4_flex 374782 |
| mixed-1m | 1,228 | 1,316 | **0.934** (loss) | 1,151 | **1.067** (win) | 1,229 | **0.995** (tie) | sizes clever 448097 liblz4 448097 lz4_flex 450420 |
| src-1m | 809 | 856 | **0.940** (loss) | 770 | **1.052** (win) | 842 | **0.953** (tie) | sizes clever 441273 liblz4 441273 lz4_flex 446155 |
| bin-4m | 874 | 937 | **0.934** (loss) | 847 | **1.031** (tie) | 929 | **0.941** (loss) | sizes clever 1699734 liblz4 1699734 lz4_flex 1712564 |
| json-4m | 3,127 | 2,987 | **1.046** (tie) | 2,344 | **1.336** (win) | 2,599 | **1.207** (win) | sizes clever 1237317 liblz4 1237317 lz4_flex 1245465 |
| mixed-4m | 1,072 | 1,147 | **0.931** (loss) | 999 | **1.069** (win) | 1,099 | **0.974** (tie) | sizes clever 1794539 liblz4 1794539 lz4_flex 1806180 |
| src-4m | 742 | 801 | **0.925** (loss) | 724 | **1.024** (tie) | 788 | **0.941** (loss) | sizes clever 1694108 liblz4 1694108 lz4_flex 1715860 |
| bin-16m | 847 | 915 | **0.926** (loss) | 822 | **1.030** (tie) | 901 | **0.936** (loss) | sizes clever 7592408 liblz4 7592408 lz4_flex 7641226 |
| mixed-16m | 1,075 | 1,148 | **0.937** (loss) | 999 | **1.074** (win) | 1,099 | **0.977** (tie) | sizes clever 7499426 liblz4 7499426 lz4_flex 7539176 |
| src-16m | 919 | 971 | **0.945** (loss) | 881 | **1.042** (tie) | 962 | **0.954** (tie) | sizes clever 6470512 liblz4 6470512 lz4_flex 6443873 |

### compress frame (64K linked, L9)

| input | Clever MB/s | liblz4 MB/s | liblz4 / Clever | |
|---|---:|---:|---|---|
| bin-64k | 167 | 187 | **0.895** (loss) | sizes clever 26459 liblz4 26459 |
| json-64k | 280 | 319 | **0.871** (loss) | sizes clever 17808 liblz4 17808 |
| mixed-64k | 148 | 163 | **0.917** (loss) | sizes clever 28688 liblz4 28688 |
| src-64k | 122 | 142 | **0.861** (loss) | sizes clever 24827 liblz4 24827 |
| bin-1m | 81 | 89 | **0.906** (loss) | sizes clever 333757 liblz4 333757 |
| json-1m | 162 | 178 | **0.911** (loss) | sizes clever 306869 liblz4 306869 |
| mixed-1m | 102 | 112 | **0.916** (loss) | sizes clever 355045 liblz4 355045 |
| src-1m | 65 | 71 | **0.910** (loss) | sizes clever 327767 liblz4 327767 |
| bin-4m | 82 | 91 | **0.897** (loss) | sizes clever 1306395 liblz4 1306395 |
| json-4m | 127 | 146 | **0.873** (loss) | sizes clever 998698 liblz4 998698 |
| mixed-4m | 101 | 112 | **0.900** (loss) | sizes clever 1403797 liblz4 1403797 |
| src-4m | 62 | 68 | **0.910** (loss) | sizes clever 1244496 liblz4 1244496 |
| bin-16m | 74 | 82 | **0.894** (loss) | sizes clever 5758252 liblz4 5758252 |
| mixed-16m | 97 | 108 | **0.902** (loss) | sizes clever 5871368 liblz4 5871368 |
| src-16m | 75 | 83 | **0.902** (loss) | sizes clever 4618824 liblz4 4618824 |

### compress block (HC 3)

| input | Clever MB/s | liblz4 MB/s | liblz4 / Clever | |
|---|---:|---:|---|---|
| bin-64k | 451 | 466 | **0.968** (tie) | ratio 2.446 |
| json-64k | 656 | 745 | **0.881** (loss) | ratio 3.630 |
| mixed-64k | 417 | 422 | **0.986** (tie) | ratio 2.261 |
| src-64k | 390 | 406 | **0.960** (tie) | ratio 2.595 |
| bin-1m | 202 | 221 | **0.908** (loss) | ratio 3.038 |
| json-1m | 263 | 294 | **0.895** (loss) | ratio 3.398 |
| mixed-1m | 198 | 218 | **0.914** (loss) | ratio 2.905 |
| src-1m | 184 | 206 | **0.897** (loss) | ratio 3.089 |
| bin-4m | 200 | 220 | **0.911** (loss) | ratio 3.103 |
| json-4m | 185 | 207 | **0.892** (loss) | ratio 2.787 |
| mixed-4m | 190 | 209 | **0.911** (loss) | ratio 2.931 |
| src-4m | 189 | 210 | **0.901** (loss) | ratio 3.241 |
| bin-16m | 167 | 182 | **0.912** (loss) | ratio 2.821 |
| mixed-16m | 181 | 200 | **0.909** (loss) | ratio 2.806 |
| src-16m | 191 | 210 | **0.904** (loss) | ratio 3.510 |

### compress block (HC 9)

| input | Clever MB/s | liblz4 MB/s | liblz4 / Clever | |
|---|---:|---:|---|---|
| bin-64k | 159 | 179 | **0.896** (loss) | ratio 2.478 |
| json-64k | 266 | 303 | **0.872** (loss) | ratio 3.683 |
| mixed-64k | 149 | 159 | **0.900** (loss) | ratio 2.286 |
| src-64k | 132 | 148 | **0.885** (loss) | ratio 2.641 |
| bin-1m | 80 | 89 | **0.905** (loss) | ratio 3.143 |
| json-1m | 160 | 176 | **0.908** (loss) | ratio 3.419 |
| mixed-1m | 103 | 112 | **0.916** (loss) | ratio 2.955 |
| src-1m | 65 | 71 | **0.911** (loss) | ratio 3.201 |
| bin-4m | 82 | 91 | **0.904** (loss) | ratio 3.212 |
| json-4m | 128 | 143 | **0.894** (loss) | ratio 2.806 |
| mixed-4m | 94 | 103 | **0.917** (loss) | ratio 2.989 |
| src-4m | 59 | 65 | **0.920** (loss) | ratio 3.372 |
| bin-16m | 74 | 82 | **0.903** (loss) | ratio 2.915 |
| mixed-16m | 95 | 103 | **0.908** (loss) | ratio 2.859 |
| src-16m | 69 | 75 | **0.911** (loss) | ratio 3.635 |

### compress block (HC 12)

| input | Clever MB/s | liblz4 MB/s | liblz4 / Clever | |
|---|---:|---:|---|---|
| bin-64k | 49 | 56 | **0.852** (loss) | ratio 2.481 |
| json-64k | 71 | 82 | **0.877** (loss) | ratio 3.696 |
| mixed-64k | 53 | 63 | **0.848** (loss) | ratio 2.290 |
| src-64k | 52 | 61 | **0.851** (loss) | ratio 2.654 |
| bin-1m | 34 | 39 | **0.883** (loss) | ratio 3.159 |
| json-1m | 60 | 69 | **0.870** (loss) | ratio 3.423 |
| mixed-1m | 44 | 51 | **0.866** (loss) | ratio 2.964 |
| src-1m | 33 | 37 | **0.889** (loss) | ratio 3.228 |
| bin-4m | 34 | 39 | **0.885** (loss) | ratio 3.229 |
| json-4m | 56 | 64 | **0.863** (loss) | ratio 2.809 |
| mixed-4m | 42 | 47 | **0.876** (loss) | ratio 3.000 |
| src-4m | 31 | 35 | **0.889** (loss) | ratio 3.404 |

Against liblz4: 30 wins, 19 ties, 98 losses (other / Clever time above 1.05, within 5%, below 0.95).  
Against lz4_flex: 68 wins, 17 ties, 5 losses (other / Clever time above 1.05, within 5%, below 0.95).  
Against lz4_flex-unsafe: 58 wins, 15 ties, 17 losses (other / Clever time above 1.05, within 5%, below 0.95).

## WebAssembly

`clever wasm --direct` against `clever wasm` (LLVM) in Node 24: block decompression,
block compression at acceleration 1 and at HC level 9, frame decompression and
compression (64 KiB linked blocks with the content checksum, level 1). The ratio is the
LLVM route's time over the direct emitter's (above 1: `--direct` faster).

| workload | input | LLVM route MB/s | --direct MB/s | LLVM / --direct |
|---|---|---:|---:|---|
| decompress block (accel 1) | src-64k | 3,370 | 4,097 | **1.210** (--direct faster) |
| compress block (accel 1) | src-64k | 716 | 607 | **0.849** (LLVM faster) |
| compress block (HC 9) | src-64k | 76 | 55 | **0.722** (LLVM faster) |
| decompress frame (64K linked) | src-64k | 2,554 | 2,966 | **1.166** (--direct faster) |
| compress frame (64K linked, 1) | src-64k | 673 | 565 | **0.840** (LLVM faster) |
| decompress block (accel 1) | json-64k | 8,133 | 7,047 | **0.860** (LLVM faster) |
| compress block (accel 1) | json-64k | 1,868 | 1,383 | **0.733** (LLVM faster) |
| compress block (HC 9) | json-64k | 179 | 117 | **0.655** (LLVM faster) |
| decompress frame (64K linked) | json-64k | 4,960 | 4,552 | **0.917** (LLVM faster) |
| compress frame (64K linked, 1) | json-64k | 1,681 | 1,262 | **0.744** (LLVM faster) |
| decompress block (accel 1) | bin-64k | 5,045 | 5,030 | **1.006** (tie) |
| compress block (accel 1) | bin-64k | 924 | 717 | **0.778** (LLVM faster) |
| compress block (HC 9) | bin-64k | 103 | 73 | **0.708** (LLVM faster) |
| decompress frame (64K linked) | bin-64k | 3,492 | 3,447 | **0.994** (tie) |
| compress frame (64K linked, 1) | bin-64k | 871 | 688 | **0.793** (LLVM faster) |
| decompress block (accel 1) | mixed-64k | 4,198 | 4,936 | **1.175** (--direct faster) |
| compress block (accel 1) | mixed-64k | 919 | 716 | **0.779** (LLVM faster) |
| compress block (HC 9) | mixed-64k | 96 | 68 | **0.691** (LLVM faster) |
| decompress frame (64K linked) | mixed-64k | 3,163 | 3,562 | **1.127** (--direct faster) |
| compress frame (64K linked, 1) | mixed-64k | 852 | 668 | **0.789** (LLVM faster) |
| decompress block (accel 1) | src-1m | 4,330 | 4,221 | **0.989** (tie) |
| compress block (accel 1) | src-1m | 538 | 459 | **0.844** (LLVM faster) |
| compress block (HC 9) | src-1m | 43 | 35 | **0.809** (LLVM faster) |
| decompress frame (64K linked) | src-1m | 3,150 | 3,127 | **0.991** (tie) |
| compress frame (64K linked, 1) | src-1m | 519 | 438 | **0.851** (LLVM faster) |
| decompress block (accel 1) | json-1m | 19,067 | 9,920 | **0.523** (LLVM faster) |
| compress block (accel 1) | json-1m | 2,236 | 1,489 | **0.661** (LLVM faster) |
| compress block (HC 9) | json-1m | 125 | 95 | **0.756** (LLVM faster) |
| decompress frame (64K linked) | json-1m | 7,410 | 5,366 | **0.731** (LLVM faster) |
| compress frame (64K linked, 1) | json-1m | 1,826 | 1,281 | **0.710** (LLVM faster) |
| decompress block (accel 1) | bin-1m | 5,800 | 4,349 | **0.758** (LLVM faster) |
| compress block (accel 1) | bin-1m | 653 | 521 | **0.792** (LLVM faster) |
| compress block (HC 9) | bin-1m | 55 | 43 | **0.788** (LLVM faster) |
| decompress frame (64K linked) | bin-1m | 3,895 | 3,181 | **0.822** (LLVM faster) |
| compress frame (64K linked, 1) | bin-1m | 583 | 487 | **0.821** (LLVM faster) |
| decompress block (accel 1) | mixed-1m | 6,575 | 5,154 | **0.787** (LLVM faster) |
| compress block (accel 1) | mixed-1m | 819 | 621 | **0.763** (LLVM faster) |
| compress block (HC 9) | mixed-1m | 71 | 55 | **0.779** (LLVM faster) |
| decompress frame (64K linked) | mixed-1m | 4,237 | 3,621 | **0.857** (LLVM faster) |
| compress frame (64K linked, 1) | mixed-1m | 779 | 613 | **0.783** (LLVM faster) |

--direct against the LLVM route: faster on 4, a tie on 4, slower on 32.
