# Benchmarks

clever-regex against Rust `regex` 1.13.2 and PCRE2 10.49 (its JIT and its interpreter), in
process, on one machine; and clever-regex's two WebAssembly builds in Node. The numbers are
round 1: the code of commit `bca8c1c` (`src/` tree `0f17c95`; the next commit adds a law
only). The raw log is `bench/results/round1-2026-11-23.txt`; `bench/run.sh` reproduces it
and `bench/report.py` makes these tables from it.

**Summary.**

- **Against Rust regex: 39 wins, 7 ties, 9 losses** over 55 rows (ratio = clever-regex's
  time / Rust's, the median of 5 paired rounds; within 5% of 1 is a tie).
  - Every literal, multi-literal, dense, sparse, no-match and compilation row is a win or a
    tie: literals 0.82–0.86, case-insensitive literals 0.29 and 0.60, keyword sets
    0.77–1.02, dense matches 0.79–0.83.
  - Structured extraction: 8 wins, 1 loss (IPv4, 1.07). Captures: 2 wins, 1 tie.
  - The losses: `spans/word` (1.17: 261,042 short matches, each a call of `find_next`
    with a forward and a reverse search; counting the same matches is 0.83), IPv4
    extraction (1.07), and 7 ReDoS rows on 20 to 100 bytes of haystack, where both engines
    take 14–73 ns and clever-regex's fixed cost per search is 2–36 ns higher.
- **ReDoS.** Every engine of clever-regex is linear: on `^(a?){n}a{n}$`, PCRE2's JIT
  takes 1.9 ms at n = 20 and stops at its match limit from n = 25 (4.6 ms, no answer), its
  interpreter 25 ms and 120 ms; clever-regex takes 23 to 73 ns. On `(a+)+b` and `(a|aa)+b`
  over 10,000 bytes clever-regex answers in 94 ns (its reverse-inner search looks for the
  required `b` first), Rust regex in 2.4 µs, PCRE2 in 172–186 ns.
- **Against PCRE2's JIT,** a backtracker compiled to machine code: clever-regex wins or
  ties on literals (0.44–1.01), wins on literal sets and case-insensitive search
  (0.11–0.66), e-mail extraction (0.38), and everything that backtracks; PCRE2's JIT is
  faster on dense matches (1.38–1.56), six of the nine extraction rows (1.16–2.06) and two
  of the three captures rows (1.88, 2.40), where each match is short and a JIT-compiled
  matcher does very little per match.
- **WebAssembly.** The LLVM route runs DFA-bound rows at 1.4–1.8× native time, but the
  Teddy rows (alt/3, alt/10, alt/ci) 64–81× slower: on the wasm C route Clever lowers
  `lookup16` (NEON `TBL`, which Teddy and shufti use) to a loop over the lanes, not to
  `i8x16.swizzle`. (Byte sets of up to three runs use range compares and are not
  affected.) The direct emitter scalarizes every vector operation, so the literal rows are
  4–21× slower than through LLVM; DFA-bound rows are within 1–7%.

## Method

- **Engines.** clever-regex: `dist`-style C (`clever c`, `CLEVER_TV=strict`) compiled with
  clang `-O3 -mcpu=native` into `bench/c/bench.c`, one program and one workspace per row.
  PCRE2: Homebrew's 10.49 (prebuilt), `pcre2_match` and `pcre2_jit_match`, no UTF mode, in
  the same process. Rust: `bench/rust` with `regex` = 1.13.2, `regex::bytes` with
  `unicode(false)` (the semantics clever-regex implements), `--release`,
  `-C target-cpu=native`, LTO, one codegen unit. Wasm: `clever wasm --direct` and `clever
  wasm` (LLVM, `-msimd128`) in Node 24.
- **Measure.** Per row and engine: compile, one untimed run, then timed samples for 200 ms
  (at least 3); a sample is a batch of runs lasting at least 20 µs (the clock ticks every
  ~42 ns), timed together. A row's time in a round is its best sample; the tables give the
  median over 5 rounds. Rounds alternate the order of the C and Rust processes. Ratios are
  paired by round, with the number of rounds clever-regex was faster.
- **Kinds.** `count`: the number of `find_iter` matches (Rust 1.13's `Matches::count` reads
  match ends only, as clever-regex's count does when no match can be empty). `spans`: every
  match with its span (find_iter / `clever_regex_find_next`), the same work everywhere.
  `captures`: `captures_iter`, every group read. `ismatch`: one `is_match`. `compile`: the
  pattern compiled (clever-regex: into its compile buffer, the program copied out; no
  workspace, which Rust's `Regex::new` does not build either). PCRE2 iterates as
  pcre2demo.c does.
- **Agreement.** Every row's match count (and for captures and spans rows the checksum of
  the spans) agrees between clever-regex and Rust regex, and with PCRE2 where PCRE2
  answers.
- **Host.** Apple M5 Max (18 cores), macOS 27.3, one thread. The run held the host lock
  (`tools/heavy.sh`) and started at a 1-minute load average of 3.8; other sessions on the
  host raised it to 3.5–10.3 between rounds. Paired ratios absorb most of that.
- **Corpora** (`bench/corpus.py`, SHA-256 in the log): `prose`, 1.5 MiB of the Markdown of
  cleverlang `2dc97bc7`; `code`, 4 MiB of its `.clv` and `.lean` sources; `json`, 2 MiB of
  its JSON; `logs`, 4 MiB of seeded synthetic web-server logs; `random`, 4 MiB of seeded
  random bytes.

## Results

### Literal search

| row | clever-regex | throughput | Rust regex | ratio (rounds won) | PCRE2 JIT | ratio | PCRE2 | ratio | counts |
|---|---:|---:|---:|---|---:|---|---:|---|---|
| literal/common | 133.9 us | 11,749 MB/s | 174.0 us | **0.84** (5/5, win) | 246.4 us | **0.54** (5/5, win) | 2.27 ms | **0.06** (5/5, win) | 12,775 agree |
| literal/word | 35.8 us | 43,894 MB/s | 47.3 us | **0.82** (5/5, win) | 42.6 us | **0.85** (5/5, win) | 138.0 us | **0.26** (5/5, win) | 983 agree |
| literal/rare | 27.2 us | 57,807 MB/s | 34.7 us | **0.84** (5/5, win) | 27.0 us | **1.01** (1/5, tie) | 86.7 us | **0.31** (5/5, win) | 0 agree |
| literal/phrase | 29.5 us | 53,317 MB/s | 37.9 us | **0.85** (5/5, win) | 58.8 us | **0.50** (5/5, win) | 2.09 ms | **0.01** (5/5, win) | 12 agree |
| literal/none | 26.0 us | 60,593 MB/s | 30.2 us | **0.86** (5/5, win) | 26.8 us | **0.97** (5/5, tie) | 59.7 us | **0.44** (5/5, win) | 0 agree |
| literal/ci | 44.5 us | 35,378 MB/s | 164.6 us | **0.29** (5/5, win) | 67.0 us | **0.66** (5/5, win) | 367.5 us | **0.12** (5/5, win) | 774 agree |
| literal/code | 79.8 us | 52,565 MB/s | 104.6 us | **0.85** (5/5, win) | 182.6 us | **0.44** (5/5, win) | 1.64 ms | **0.05** (5/5, win) | 58 agree |

### Multiple literals

| row | clever-regex | throughput | Rust regex | ratio (rounds won) | PCRE2 JIT | ratio | PCRE2 | ratio | counts |
|---|---:|---:|---:|---|---:|---|---:|---|---|
| alt/3 | 140.2 us | 11,221 MB/s | 190.2 us | **0.77** (5/5, win) | 1.26 ms | **0.11** (5/5, win) | 785.1 us | **0.18** (5/5, win) | 2,022 agree |
| alt/10 | 187.1 us | 8,405 MB/s | 242.8 us | **0.83** (5/5, win) | 2.77 ms | **0.07** (5/5, win) | 21.85 ms | **0.01** (5/5, win) | 3,372 agree |
| alt/keywords | 4.35 ms | 965 MB/s | 4.63 ms | **1.02** (2/5, tie) | 10.01 ms | **0.44** (5/5, win) | 41.23 ms | **0.11** (5/5, win) | 35,645 agree |
| alt/ci | 474.0 us | 8,848 MB/s | 855.1 us | **0.60** (5/5, win) | 3.35 ms | **0.14** (5/5, win) | 13.54 ms | **0.04** (5/5, win) | 9,663 agree |

### Structured extraction

| row | clever-regex | throughput | Rust regex | ratio (rounds won) | PCRE2 JIT | ratio | PCRE2 | ratio | counts |
|---|---:|---:|---:|---|---:|---|---:|---|---|
| extract/email | 1.20 ms | 3,492 MB/s | 1.42 ms | **0.87** (5/5, win) | 3.10 ms | **0.38** (5/5, win) | 50.30 ms | **0.02** (5/5, win) | 17,439 agree |
| extract/url | 732.0 us | 5,730 MB/s | 1.04 ms | **0.67** (5/5, win) | 529.4 us | **1.36** (0/5, loss) | 1.24 ms | **0.58** (5/5, win) | 17,439 agree |
| extract/ipv4 | 5.21 ms | 805 MB/s | 5.13 ms | **1.07** (1/5, loss) | 4.46 ms | **1.16** (0/5, loss) | 19.36 ms | **0.27** (5/5, win) | 17,439 agree |
| extract/date | 666.7 us | 6,291 MB/s | 897.4 us | **0.80** (5/5, win) | 559.5 us | **1.18** (0/5, loss) | 17.86 ms | **0.04** (5/5, win) | 17,439 agree |
| extract/timestamp | 826.1 us | 5,077 MB/s | 906.6 us | **0.95** (3/5, win) | 387.4 us | **2.06** (0/5, loss) | 15.22 ms | **0.05** (5/5, win) | 17,439 agree |
| extract/hex | 352.5 us | 11,897 MB/s | 504.9 us | **0.73** (5/5, win) | 342.8 us | **1.01** (1/5, tie) | 3.51 ms | **0.10** (5/5, win) | 17,439 agree |
| extract/ident | 11.97 ms | 350 MB/s | 15.76 ms | **0.78** (5/5, win) | 12.75 ms | **0.94** (5/5, win) | 28.70 ms | **0.42** (5/5, win) | 653,064 agree |
| extract/json-key | 1.73 ms | 1,214 MB/s | 2.06 ms | **0.82** (4/5, win) | 1.09 ms | **1.49** (0/5, loss) | 2.67 ms | **0.62** (5/5, win) | 32,638 agree |
| extract/number | 3.94 ms | 532 MB/s | 6.17 ms | **0.65** (5/5, win) | 3.10 ms | **1.26** (0/5, loss) | 9.44 ms | **0.42** (5/5, win) | 170,863 agree |

### Dense matches

| row | clever-regex | throughput | Rust regex | ratio (rounds won) | PCRE2 JIT | ratio | PCRE2 | ratio | counts |
|---|---:|---:|---:|---|---:|---|---:|---|---|
| dense/word | 6.11 ms | 257 MB/s | 7.46 ms | **0.83** (5/5, win) | 4.39 ms | **1.38** (0/5, loss) | 8.93 ms | **0.68** (5/5, win) | 261,042 agree |
| dense/lower | 5.67 ms | 277 MB/s | 7.07 ms | **0.83** (5/5, win) | 3.61 ms | **1.56** (0/5, loss) | 7.99 ms | **0.70** (5/5, win) | 225,480 agree |
| dense/space | 4.67 ms | 337 MB/s | 6.18 ms | **0.79** (5/5, win) | 3.38 ms | **1.38** (0/5, loss) | 7.88 ms | **0.57** (5/5, win) | 250,097 agree |

### Sparse matches

| row | clever-regex | throughput | Rust regex | ratio (rounds won) | PCRE2 JIT | ratio | PCRE2 | ratio | counts |
|---|---:|---:|---:|---|---:|---|---:|---|---|
| sparse/year | 630.2 us | 2,496 MB/s | 824.7 us | **0.78** (5/5, win) | 639.1 us | **0.99** (4/5, tie) | 1.67 ms | **0.37** (5/5, win) | 1,571 agree |
| sparse/ing | 1.86 ms | 844 MB/s | 1.97 ms | **0.94** (5/5, win) | 2.63 ms | **0.71** (5/5, win) | 37.29 ms | **0.05** (5/5, win) | 3,088 agree |
| sparse/heading | 36.0 us | 43,740 MB/s | 43.3 us | **0.87** (5/5, win) | 44.7 us | **0.81** (5/5, win) | 1.41 ms | **0.03** (5/5, win) | 735 agree |

### No match

| row | clever-regex | throughput | Rust regex | ratio (rounds won) | PCRE2 JIT | ratio | PCRE2 | ratio | counts |
|---|---:|---:|---:|---|---:|---|---:|---|---|
| none/digits | 611.8 us | 2,571 MB/s | 800.6 us | **0.84** (5/5, win) | 649.9 us | **0.94** (4/5, win) | 1.72 ms | **0.35** (5/5, win) | 10 agree |
| none/random | 4.88 ms | 859 MB/s | 5.12 ms | **0.94** (5/5, win) | 3.34 ms | **1.47** (0/5, loss) | 8.84 ms | **0.52** (5/5, win) | 0 agree |
| none/ismatch | 4.89 ms | 858 MB/s | 5.13 ms | **0.95** (5/5, tie) | 3.27 ms | **1.45** (0/5, loss) | 8.97 ms | **0.53** (5/5, win) | 0 agree |

### Every match with its span (find_iter)

| row | clever-regex | throughput | Rust regex | ratio (rounds won) | PCRE2 JIT | ratio | PCRE2 | ratio | counts |
|---|---:|---:|---:|---|---:|---|---:|---|---|
| spans/word | 11.13 ms | 141 MB/s | 9.80 ms | **1.17** (0/5, loss) | 5.00 ms | **2.23** (0/5, loss) | 9.84 ms | **1.13** (0/5, loss) | 261,042 agree |
| spans/ident | 23.04 ms | 182 MB/s | 25.60 ms | **1.02** (2/5, tie) | 13.97 ms | **1.63** (0/5, loss) | 30.50 ms | **0.76** (5/5, win) | 653,064 agree |
| spans/email | 1.29 ms | 3,248 MB/s | 1.31 ms | **1.00** (4/5, tie) | 3.27 ms | **0.39** (5/5, win) | 51.28 ms | **0.02** (5/5, win) | 17,439 agree |
| spans/date | 745.9 us | 5,623 MB/s | 883.7 us | **0.90** (5/5, win) | 617.1 us | **1.22** (0/5, loss) | 18.08 ms | **0.04** (5/5, win) | 17,439 agree |
| spans/alt | 164.2 us | 9,581 MB/s | 179.3 us | **0.94** (4/5, win) | 1.35 ms | **0.12** (5/5, win) | 824.9 us | **0.20** (5/5, win) | 2,022 agree |
| spans/heading | 62.3 us | 25,250 MB/s | 65.5 us | **0.98** (3/5, tie) | 45.0 us | **1.38** (0/5, loss) | 1.31 ms | **0.05** (5/5, win) | 735 agree |

### Capture groups

| row | clever-regex | throughput | Rust regex | ratio (rounds won) | PCRE2 JIT | ratio | PCRE2 | ratio | counts |
|---|---:|---:|---:|---|---:|---|---:|---|---|
| captures/date | 1.22 ms | 3,425 MB/s | 1.59 ms | **0.77** (5/5, win) | 652.5 us | **1.88** (0/5, loss) | 21.81 ms | **0.06** (5/5, win) | 17,439 agree |
| captures/kv | 9.25 ms | 454 MB/s | 9.89 ms | **1.00** (2/5, tie) | 3.88 ms | **2.40** (0/5, loss) | 59.35 ms | **0.15** (5/5, win) | 52,317 agree |
| captures/email | 3.07 ms | 1,368 MB/s | 3.35 ms | **0.91** (4/5, win) | 3.23 ms | **0.95** (5/5, tie) | 65.47 ms | **0.05** (5/5, win) | 17,439 agree |

### ReDoS: adversarial patterns, no match (n = haystack length)

| row | clever-regex | throughput | Rust regex | ratio (rounds won) | PCRE2 JIT | ratio | PCRE2 | ratio | counts |
|---|---:|---:|---:|---|---:|---|---:|---|---|
| redos/nested-20 | 14 ns | 1,429 MB/s | 17 ns | **0.93** (4/5, win) | 8 ns | **1.75** (0/5, loss) | 14 ns | **1.00** (0/5, tie) | 0 agree |
| redos/nested-25 | 17 ns | 1,471 MB/s | 15 ns | **1.13** (0/5, loss) | 8 ns | **2.00** (0/5, loss) | 14 ns | **1.21** (0/5, loss) | 0 agree |
| redos/nested-30 | 20 ns | 1,500 MB/s | 18 ns | **1.17** (0/5, loss) | 8 ns | **2.38** (0/5, loss) | 14 ns | **1.43** (0/5, loss) | 0 agree |
| redos/nested-100 | 16 ns | 6,250 MB/s | 35 ns | **0.47** (5/5, win) | 9 ns | **1.78** (0/5, loss) | 15 ns | **1.07** (0/5, loss) | 0 agree |
| redos/nested-1000 | 25 ns | 40,000 MB/s | 261 ns | **0.10** (5/5, win) | 22 ns | **1.13** (0/5, loss) | 30 ns | **0.83** (5/5, win) | 0 agree |
| redos/nested-10000 | 94 ns | 106,383 MB/s | 2.4 us | **0.04** (5/5, win) | 172 ns | **0.54** (5/5, win) | 184 ns | **0.51** (5/5, win) | 0 agree |
| redos/alt-20 | 16 ns | 1,250 MB/s | 16 ns | **1.00** (1/5, tie) | 8 ns | **1.89** (0/5, loss) | 15 ns | **1.07** (0/5, loss) | 0 agree |
| redos/alt-30 | 22 ns | 1,364 MB/s | 16 ns | **1.35** (0/5, loss) | 8 ns | **2.62** (0/5, loss) | 14 ns | **1.57** (0/5, loss) | 0 agree |
| redos/alt-100 | 16 ns | 6,250 MB/s | 35 ns | **0.48** (5/5, win) | 9 ns | **1.78** (0/5, loss) | 16 ns | **1.06** (0/5, loss) | 0 agree |
| redos/alt-10000 | 94 ns | 106,383 MB/s | 2.5 us | **0.04** (5/5, win) | 176 ns | **0.53** (5/5, win) | 186 ns | **0.51** (5/5, win) | 0 agree |
| redos/optional-20 | 23 ns | 870 MB/s | 14 ns | **1.67** (0/5, loss) | 1.90 ms | **0.00** (5/5, win) | 25.38 ms | **0.00** (5/5, win) | 1 agree |
| redos/optional-25 | 24 ns | 1,042 MB/s | 15 ns | **1.69** (0/5, loss) | 4.63 ms | match limit | 124.07 ms | match limit | 1 agree |
| redos/optional-30 | 28 ns | 1,071 MB/s | 16 ns | **1.72** (0/5, loss) | 4.60 ms | match limit | 118.60 ms | match limit | 1 agree |
| redos/optional-100 | 73 ns | 1,370 MB/s | 37 ns | **2.19** (0/5, loss) | 4.95 ms | match limit | 121.81 ms | match limit | 1 agree |

### Compilation

| row | clever-regex | throughput | Rust regex | ratio (rounds won) | PCRE2 JIT | ratio | PCRE2 | ratio | counts |
|---|---:|---:|---:|---|---:|---|---:|---|---|
| compile/literal | 750 ns |  | 1.8 us | **0.42** (5/5, win) | 1.6 us | **0.44** (5/5, win) | 250 ns | **3.20** (0/5, loss) | 1 agree |
| compile/email | 3.3 us |  | 8.8 us | **0.40** (5/5, win) | 2.2 us | **1.44** (0/5, loss) | 416 ns | **7.21** (0/5, loss) | 1 agree |
| compile/keywords | 5.6 us |  | 52.8 us | **0.11** (5/5, win) | 4.4 us | **1.24** (0/5, loss) | 1.0 us | **5.39** (0/5, loss) | 1 agree |

Against Rust regex: 39 wins, 7 ties, 9 losses (ratio below 0.95, within 5%, above 1.05).

## WebAssembly

The count and is_match rows on both wasm builds (Node 24, V8). "direct / LLVM" is the
paired ratio of the two.

| row | clever wasm --direct | clever wasm (LLVM) | direct / LLVM | native C |
|---|---:|---:|---|---:|
| literal/common | 1.24 ms | 301.3 us | **3.78** (0/5) | 133.9 us |
| literal/word | 849.5 us | 50.8 us | **15.77** (0/5) | 35.8 us |
| literal/rare | 756.8 us | 36.1 us | **20.84** (0/5) | 27.2 us |
| literal/phrase | 791.2 us | 39.6 us | **19.95** (0/5) | 29.5 us |
| literal/none | 720.2 us | 33.1 us | **20.95** (0/5) | 26.0 us |
| literal/ci | 765.2 us | 53.4 us | **14.32** (0/5) | 44.5 us |
| literal/code | 2.01 ms | 104.5 us | **19.78** (0/5) | 79.8 us |
| alt/3 | 19.55 ms | 11.22 ms | **1.71** (0/5) | 140.2 us |
| alt/10 | 26.21 ms | 15.16 ms | **1.70** (0/5) | 187.1 us |
| alt/keywords | 43.74 ms | 28.90 ms | **1.51** (0/5) | 4.35 ms |
| alt/ci | 52.66 ms | 30.36 ms | **1.70** (0/5) | 474.0 us |
| extract/email | 3.08 ms | 1.80 ms | **1.71** (0/5) | 1.20 ms |
| extract/url | 3.10 ms | 941.4 us | **3.34** (0/5) | 732.0 us |
| extract/ipv4 | 18.53 ms | 7.55 ms | **2.45** (0/5) | 5.21 ms |
| extract/date | 2.69 ms | 1.07 ms | **2.52** (0/5) | 666.7 us |
| extract/timestamp | 3.17 ms | 1.28 ms | **2.49** (0/5) | 826.1 us |
| extract/hex | 2.66 ms | 481.8 us | **5.52** (0/5) | 352.5 us |
| extract/ident | 18.59 ms | 17.34 ms | **1.07** (0/5) | 11.97 ms |
| extract/json-key | 4.41 ms | 3.19 ms | **1.37** (0/5) | 1.73 ms |
| extract/number | 10.43 ms | 5.56 ms | **1.96** (0/5) | 3.94 ms |
| dense/word | 8.83 ms | 8.49 ms | **1.06** (0/5) | 6.11 ms |
| dense/lower | 8.47 ms | 8.05 ms | **1.07** (0/5) | 5.67 ms |
| dense/space | 7.18 ms | 6.99 ms | **1.05** (0/5) | 4.67 ms |
| sparse/year | 2.88 ms | 854.3 us | **3.31** (0/5) | 630.2 us |
| sparse/ing | 3.12 ms | 2.89 ms | **1.02** (0/5) | 1.86 ms |
| sparse/heading | 438.9 us | 59.2 us | **7.77** (0/5) | 36.0 us |
| none/digits | 2.84 ms | 850.4 us | **3.33** (0/5) | 611.8 us |
| none/random | 8.20 ms | 7.67 ms | **1.03** (0/5) | 4.88 ms |
| none/ismatch | 8.21 ms | 7.65 ms | **1.01** (0/5) | 4.89 ms |
| redos/nested-20 | 41 ns | 40 ns | **0.97** (4/5) | 14 ns |
| redos/nested-25 | 45 ns | 40 ns | **1.07** (0/5) | 17 ns |
| redos/nested-30 | 49 ns | 45 ns | **1.08** (0/5) | 20 ns |
| redos/nested-100 | 65 ns | 42 ns | **1.56** (0/5) | 16 ns |
| redos/nested-1000 | 271 ns | 51 ns | **5.25** (0/5) | 25 ns |
| redos/nested-10000 | 2.3 us | 127 ns | **17.90** (0/5) | 94 ns |
| redos/alt-20 | 41 ns | 41 ns | **0.98** (3/5) | 16 ns |
| redos/alt-30 | 49 ns | 45 ns | **1.08** (0/5) | 22 ns |
| redos/alt-100 | 65 ns | 41 ns | **1.56** (0/5) | 16 ns |
| redos/alt-10000 | 2.3 us | 127 ns | **17.79** (0/5) | 94 ns |
| redos/optional-20 | 55 ns | 53 ns | **1.09** (1/5) | 23 ns |
| redos/optional-25 | 59 ns | 57 ns | **1.04** (1/5) | 24 ns |
| redos/optional-30 | 64 ns | 61 ns | **1.05** (0/5) | 28 ns |
| redos/optional-100 | 143 ns | 140 ns | **1.10** (0/5) | 73 ns |

## Where clever-regex loses, and why

- **Short matches, one call each** (`spans/word` 1.17, the per-call part of the ReDoS rows):
  every `find_next` checks its workspace, dispatches on the program's strategy, and sets
  up a forward and a reverse DFA search; Rust's iterator keeps more of that state between
  matches. Counting the same matches, where clever-regex restarts inside one DFA loop, is
  0.83 of Rust.
- **IPv4 extraction** (1.07): DFA-bound over log lines whose digits come in clusters. The
  digit prefilter is used at every return to the start state, as Rust does; an adaptive
  switch-off was tried and made it 1.63 (with the prefilter off, start states stay tagged
  and the byte loop mispredicts).
- **Keyword sets with a 2-byte keyword** (`alt/keywords`, a tie at 1.02): `if` forces a
  2-byte Teddy fingerprint, and 11 distinct prefixes in 8 buckets let nibble
  cross-products through; about 40% of that scan is verifying false candidates.
- **PCRE2's JIT on dense, short matches**: a JIT-compiled backtracker that starts and
  succeeds at almost every position does less per match than two DFA scans.
- **WebAssembly**: the lowering of vector table lookups and the scalarized vectors of the
  direct emitter (above) are the Clever compiler's, not the engine's.

## Tried and rejected

- **Switching an ineffective prefilter off** (by average skip): IPv4 extraction 1.07 →
  1.63; pausing it for 8 KiB instead was as bad. The DFA now uses its prefilter at every
  start state.
- **A 4-byte Teddy fingerprint for 8 literals or fewer**: 3 bytes took alt/3 from 1.13 to
  0.93 (then 0.85 with the tables loaded once per search).
- **Re-arming the prefilter at every match restart while keeping the switch-off**: IPv4
  1.24.
