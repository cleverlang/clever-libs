# Benchmarks

clever-regex against Rust `regex` 1.13.2 and PCRE2 10.49 (its JIT and its interpreter), in
process, on one machine; and clever-regex's two WebAssembly builds in Node. The numbers are
round 2: the code of commit `b9859bf` (`src/` tree `2655017`), raw log
`bench/results/round2-2026-11-23.txt`. Round 1 (commit `bca8c1c`, raw log
`bench/results/round1-2026-11-23.txt`) is compared row by row below. `bench/run.sh`
reproduces a run; `bench/report.py LOG [--vs EARLIER-LOG]` makes these tables from it.

**Summary.**

- **Against Rust regex: 54 wins, 1 tie, 0 losses** over 55 rows (round 1: 39 wins, 7 ties,
  9 losses; ratio = clever-regex's time / Rust's, the median of 5 paired rounds; within 5%
  of 1 is a tie). Every round-1 loss and tie is a win; one round-1 win, `spans/alt`, is a
  tie (0.94 then, 0.95 now).
  - Literals 0.88–0.94, case-insensitive 0.32; literal sets 0.49–0.92; structured
    extraction 9 of 9 rows, 0.54–0.92; dense matches 0.33–0.40; sparse 0.53–0.93; no match
    0.53–0.75; every span of `find_iter` 0.43–0.75 (and the tie); captures 0.53–0.85;
    compilation 0.11–0.45.
  - The 20–100-byte ReDoS rows, round 1's fixed-cost losses (up to 2.19), take 8–30 ns:
    0.32–0.92 of Rust.
- **What round 2 changed** (docs/DESIGN.md has the details):
  - *Class runs and word runs* answered by byte tables, without an automaton (`\w+`,
    `[0-9]{4}`, `\b[A-Za-z_][A-Za-z0-9_]*\b`): `spans/word` 1.17 → 0.43, `spans/ident`
    1.02 → 0.47, dense 0.79–0.83 → 0.33–0.40, `extract/ident` 0.78 → 0.54, `sparse/year`,
    `none/digits`, `none/random` 0.53–0.75.
  - *Cost per call*: one length check where a loop reads the program (clang had hoisted the
    guard of every field read of the inlined prefilter dispatch into every search's entry),
    `prepare` on the program id and the two lengths, no reverse search for an anchored
    pattern, the byte searchers' tails as one vector: the ReDoS rows above.
  - *Fewer prefilter candidates*: a pattern led by `\b` before word bytes skips candidates
    after a word byte (`extract/ipv4` 1.07 → 0.74), and Teddy keeps 3–4-byte fingerprints
    when a literal is shorter (`if`): `alt/keywords` 1.02 → 0.49.
  - *No reverse DFA* when the match start follows from its end: after the last `\n` for a
    pattern led by `(?m)^` (`spans/heading` 0.98 → 0.64), or the start of a class run before
    an inner literal (`[A-Za-z0-9._%+-]+@`, `\d{4}-`, `(\w+)=`): `spans/email` 1.00 → 0.74,
    `captures/kv` 1.00 → 0.53, the date and e-mail rows 0.68–0.85.
- **What it cost, and what moved without a code change.** In a paired A/B of round 1's
  code against round 2's on the same host minutes apart, the literal rows take the same
  time (to 0.1 µs but `literal/common`, within its noise), and the Teddy literal-set rows (`alt/3`, `alt/10`, `alt/ci`,
  `spans/alt`) are 1–4% slower in round 2 (the Teddy changes above). Rust regex ran 7–16%
  faster on the literal and literal-set rows in this run than in round 1's (a calmer host:
  load 2.2–3.9 against 3.5–10.3), so those ratios moved from 0.82–0.86 to 0.88–0.94 and
  `spans/alt` from 0.94 to 0.95. On WebAssembly `alt/keywords` is 1.6× slower than in round
  1 (4-byte fingerprints: more `lookup16`, a lane loop there).
- **ReDoS.** Every engine of clever-regex is linear: on `^(a?){n}a{n}$`, PCRE2's JIT
  takes 1.9 ms at n = 20 and stops at its match limit from n = 25 (4.5 ms, no answer), its
  interpreter 24 ms and 118 ms; clever-regex takes 11 to 30 ns. On `(a+)+b` and `(a|aa)+b`
  over 10,000 bytes clever-regex answers in 85–91 ns (its reverse-inner search looks for
  the required `b` first), Rust regex in 2.2 µs, PCRE2 in 161–171 ns.
- **Against PCRE2's JIT,** a backtracker compiled to machine code: clever-regex wins on
  the common literals (0.44–0.85), literal sets and case-insensitive search (0.07–0.67),
  dense matches (0.56–0.69), every span of `find_iter` but dates (0.13–0.90; dates tie),
  and everything that backtracks; it ties on the uncommon literals; PCRE2's JIT is faster on four extraction rows (1.24–1.72), random
  bytes without a match (1.15–1.17), two captures rows (1.29, 1.67), the shortest ReDoS
  haystacks (7–8 ns against 9–10 ns) and the compilation of non-literal patterns.
- **WebAssembly.** The LLVM route runs DFA-bound rows at 1.04–1.73× native time, but the
  Teddy rows 23–76× slower: on the wasm C route Clever lowers `lookup16` (NEON `TBL`,
  which Teddy and shufti use) to a loop over the lanes, not to `i8x16.swizzle`. The direct
  emitter scalarizes every vector operation, so the literal rows are 4–21× slower than
  through LLVM, the rows led by a vector prefilter 1.8–5.6×, the rows bound by the DFA or
  the run tables 1.0–1.6×.

## Round 1 → round 2

clever-regex's time and its ratio to Rust regex in each round (`bench/report.py
bench/results/round2-2026-11-23.txt --vs bench/results/round1-2026-11-23.txt`).

| row | clever-regex before | now | ratio to Rust before | now |
|---|---:|---:|---|---|
| literal/common | 133.9 us | 136.8 us | **0.84** (win) | **0.90** (win) |
| literal/word | 35.8 us | 35.9 us | **0.82** (win) | **0.88** (win) |
| literal/rare | 27.2 us | 27.4 us | **0.84** (win) | **0.91** (win) |
| literal/phrase | 29.5 us | 31.3 us | **0.85** (win) | **0.90** (win) |
| literal/none | 26.0 us | 27.5 us | **0.86** (win) | **0.94** (win) |
| literal/ci | 44.5 us | 47.2 us | **0.29** (win) | **0.32** (win) |
| literal/code | 79.8 us | 84.4 us | **0.85** (win) | **0.92** (win) |
| alt/3 | 140.2 us | 148.5 us | **0.77** (win) | **0.87** (win) |
| alt/10 | 187.1 us | 197.8 us | **0.83** (win) | **0.92** (win) |
| alt/keywords | 4.35 ms | 1.95 ms | **1.02** (tie) | **0.49** (win) |
| alt/ci | 474.0 us | 505.5 us | **0.60** (win) | **0.67** (win) |
| extract/email | 1.20 ms | 877.2 us | **0.87** (win) | **0.68** (win) |
| extract/url | 732.0 us | 681.5 us | **0.67** (win) | **0.71** (win) |
| extract/ipv4 | 5.21 ms | 3.42 ms | **1.07** (loss) | **0.74** (win) |
| extract/date | 666.7 us | 560.0 us | **0.80** (win) | **0.71** (win) |
| extract/timestamp | 826.1 us | 670.8 us | **0.95** (win) | **0.84** (win) |
| extract/hex | 352.5 us | 356.9 us | **0.73** (win) | **0.79** (win) |
| extract/ident | 11.97 ms | 7.79 ms | **0.78** (win) | **0.54** (win) |
| extract/json-key | 1.73 ms | 1.69 ms | **0.82** (win) | **0.92** (win) |
| extract/number | 3.94 ms | 4.06 ms | **0.65** (win) | **0.71** (win) |
| dense/word | 6.11 ms | 2.71 ms | **0.83** (win) | **0.40** (win) |
| dense/lower | 5.67 ms | 2.54 ms | **0.83** (win) | **0.40** (win) |
| dense/space | 4.67 ms | 1.83 ms | **0.79** (win) | **0.33** (win) |
| sparse/year | 630.2 us | 374.2 us | **0.78** (win) | **0.53** (win) |
| sparse/ing | 1.86 ms | 1.74 ms | **0.94** (win) | **0.93** (win) |
| sparse/heading | 36.0 us | 36.1 us | **0.87** (win) | **0.90** (win) |
| none/digits | 611.8 us | 372.8 us | **0.84** (win) | **0.53** (win) |
| none/random | 4.88 ms | 3.60 ms | **0.94** (win) | **0.74** (win) |
| none/ismatch | 4.89 ms | 3.66 ms | **0.95** (tie) | **0.75** (win) |
| spans/word | 11.13 ms | 3.92 ms | **1.17** (loss) | **0.43** (win) |
| spans/ident | 23.04 ms | 10.54 ms | **1.02** (tie) | **0.47** (win) |
| spans/email | 1.29 ms | 934.9 us | **1.00** (tie) | **0.74** (win) |
| spans/date | 745.9 us | 584.1 us | **0.90** (win) | **0.75** (win) |
| spans/alt | 164.2 us | 160.7 us | **0.94** (win) | **0.95** (tie) |
| spans/heading | 62.3 us | 38.4 us | **0.98** (tie) | **0.64** (win) |
| captures/date | 1.22 ms | 1.04 ms | **0.77** (win) | **0.71** (win) |
| captures/kv | 9.25 ms | 4.90 ms | **1.00** (tie) | **0.53** (win) |
| captures/email | 3.07 ms | 2.68 ms | **0.91** (win) | **0.85** (win) |
| redos/nested-20 | 14 ns | 8 ns | **0.93** (win) | **0.57** (win) |
| redos/nested-25 | 17 ns | 8 ns | **1.13** (loss) | **0.57** (win) |
| redos/nested-30 | 20 ns | 8 ns | **1.17** (loss) | **0.53** (win) |
| redos/nested-100 | 16 ns | 10 ns | **0.47** (win) | **0.32** (win) |
| redos/nested-1000 | 25 ns | 16 ns | **0.10** (win) | **0.07** (win) |
| redos/nested-10000 | 94 ns | 91 ns | **0.04** (win) | **0.04** (win) |
| redos/alt-20 | 16 ns | 9 ns | **1.00** (tie) | **0.60** (win) |
| redos/alt-30 | 22 ns | 9 ns | **1.35** (loss) | **0.60** (win) |
| redos/alt-100 | 16 ns | 10 ns | **0.48** (win) | **0.32** (win) |
| redos/alt-10000 | 94 ns | 85 ns | **0.04** (win) | **0.04** (win) |
| redos/optional-20 | 23 ns | 11 ns | **1.67** (loss) | **0.92** (win) |
| redos/optional-25 | 24 ns | 12 ns | **1.69** (loss) | **0.92** (win) |
| redos/optional-30 | 28 ns | 13 ns | **1.72** (loss) | **0.88** (win) |
| redos/optional-100 | 73 ns | 30 ns | **2.19** (loss) | **0.88** (win) |
| compile/literal | 750 ns | 708 ns | **0.42** (win) | **0.45** (win) |
| compile/email | 3.3 us | 3.0 us | **0.40** (win) | **0.42** (win) |
| compile/keywords | 5.6 us | 5.4 us | **0.11** (win) | **0.11** (win) |

Verdicts round 1 → round 2: loss → win 9, tie → win 7, win → win 38, win → tie 1.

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
  (`tools/heavy.sh`), started once the 1-minute load average was below 4 (3.9), and ended
  at 2.2; round 1's ran at 3.5–10.3. Paired ratios absorb most of that, not all: see the
  summary on the literal rows.
- **Round to round.** The code check above (round 1's `src/` at `c75d0bd` against round
  2's, built the same way, alternated three times on the literal and literal-set rows) is
  separate from the logged run.
- **Corpora** (`bench/corpus.py`, SHA-256 in the log, the same in both rounds): `prose`,
  1.5 MiB of the Markdown of cleverlang `2dc97bc7`; `code`, 4 MiB of its `.clv` and `.lean`
  sources; `json`, 2 MiB of its JSON; `logs`, 4 MiB of seeded synthetic web-server logs;
  `random`, 4 MiB of seeded random bytes.

## Results

### Literal search

| row | clever-regex | throughput | Rust regex | ratio (rounds won) | PCRE2 JIT | ratio | PCRE2 | ratio | counts |
|---|---:|---:|---:|---|---:|---|---:|---|---|
| literal/common | 136.8 us | 11,502 MB/s | 155.4 us | **0.90** (5/5, win) | 251.0 us | **0.55** (5/5, win) | 2.35 ms | **0.06** (5/5, win) | 12,775 agree |
| literal/word | 35.9 us | 43,792 MB/s | 41.0 us | **0.88** (5/5, win) | 42.4 us | **0.85** (5/5, win) | 137.2 us | **0.26** (5/5, win) | 983 agree |
| literal/rare | 27.4 us | 57,368 MB/s | 29.9 us | **0.91** (5/5, win) | 28.7 us | **1.01** (1/5, tie) | 86.9 us | **0.31** (5/5, win) | 0 agree |
| literal/phrase | 31.3 us | 50,264 MB/s | 32.7 us | **0.90** (5/5, win) | 62.1 us | **0.50** (5/5, win) | 2.10 ms | **0.01** (5/5, win) | 12 agree |
| literal/none | 27.5 us | 57,283 MB/s | 27.8 us | **0.94** (5/5, win) | 28.5 us | **0.97** (5/5, tie) | 59.9 us | **0.44** (5/5, win) | 0 agree |
| literal/ci | 47.2 us | 33,288 MB/s | 142.2 us | **0.32** (5/5, win) | 67.0 us | **0.67** (5/5, win) | 374.5 us | **0.12** (5/5, win) | 774 agree |
| literal/code | 84.4 us | 49,710 MB/s | 87.7 us | **0.92** (5/5, win) | 182.3 us | **0.44** (5/5, win) | 1.65 ms | **0.05** (5/5, win) | 58 agree |

### Multiple literals

| row | clever-regex | throughput | Rust regex | ratio (rounds won) | PCRE2 JIT | ratio | PCRE2 | ratio | counts |
|---|---:|---:|---:|---|---:|---|---:|---|---|
| alt/3 | 148.5 us | 10,595 MB/s | 165.0 us | **0.87** (5/5, win) | 1.27 ms | **0.11** (5/5, win) | 805.2 us | **0.19** (5/5, win) | 2,022 agree |
| alt/10 | 197.8 us | 7,950 MB/s | 212.5 us | **0.92** (5/5, win) | 2.83 ms | **0.07** (5/5, win) | 21.83 ms | **0.01** (5/5, win) | 3,372 agree |
| alt/keywords | 1.95 ms | 2,155 MB/s | 3.93 ms | **0.49** (5/5, win) | 10.17 ms | **0.19** (5/5, win) | 41.52 ms | **0.05** (5/5, win) | 35,645 agree |
| alt/ci | 505.5 us | 8,297 MB/s | 741.9 us | **0.67** (5/5, win) | 3.41 ms | **0.15** (5/5, win) | 13.48 ms | **0.04** (5/5, win) | 9,663 agree |

### Structured extraction

| row | clever-regex | throughput | Rust regex | ratio (rounds won) | PCRE2 JIT | ratio | PCRE2 | ratio | counts |
|---|---:|---:|---:|---|---:|---|---:|---|---|
| extract/email | 877.2 us | 4,781 MB/s | 1.30 ms | **0.68** (5/5, win) | 3.17 ms | **0.27** (5/5, win) | 50.04 ms | **0.02** (5/5, win) | 17,439 agree |
| extract/url | 681.5 us | 6,155 MB/s | 943.0 us | **0.71** (5/5, win) | 534.4 us | **1.24** (0/5, loss) | 1.27 ms | **0.53** (5/5, win) | 17,439 agree |
| extract/ipv4 | 3.42 ms | 1,227 MB/s | 4.59 ms | **0.74** (5/5, win) | 4.54 ms | **0.75** (5/5, win) | 19.26 ms | **0.18** (5/5, win) | 17,439 agree |
| extract/date | 560.0 us | 7,489 MB/s | 789.3 us | **0.71** (5/5, win) | 567.8 us | **0.99** (3/5, tie) | 17.94 ms | **0.03** (5/5, win) | 17,439 agree |
| extract/timestamp | 670.8 us | 6,252 MB/s | 795.7 us | **0.84** (5/5, win) | 388.4 us | **1.72** (0/5, loss) | 15.36 ms | **0.04** (5/5, win) | 17,439 agree |
| extract/hex | 356.9 us | 11,753 MB/s | 454.6 us | **0.79** (5/5, win) | 358.5 us | **1.01** (2/5, tie) | 3.63 ms | **0.10** (5/5, win) | 17,439 agree |
| extract/ident | 7.79 ms | 538 MB/s | 14.34 ms | **0.54** (5/5, win) | 12.92 ms | **0.61** (5/5, win) | 28.54 ms | **0.27** (5/5, win) | 653,064 agree |
| extract/json-key | 1.69 ms | 1,241 MB/s | 1.84 ms | **0.92** (3/5, win) | 1.09 ms | **1.54** (0/5, loss) | 2.75 ms | **0.61** (5/5, win) | 32,638 agree |
| extract/number | 4.06 ms | 517 MB/s | 5.53 ms | **0.71** (5/5, win) | 3.16 ms | **1.25** (0/5, loss) | 9.56 ms | **0.42** (5/5, win) | 170,863 agree |

### Dense matches

| row | clever-regex | throughput | Rust regex | ratio (rounds won) | PCRE2 JIT | ratio | PCRE2 | ratio | counts |
|---|---:|---:|---:|---|---:|---|---:|---|---|
| dense/word | 2.71 ms | 581 MB/s | 6.86 ms | **0.40** (5/5, win) | 4.52 ms | **0.60** (5/5, win) | 9.05 ms | **0.30** (5/5, win) | 261,042 agree |
| dense/lower | 2.54 ms | 619 MB/s | 6.40 ms | **0.40** (5/5, win) | 3.72 ms | **0.69** (5/5, win) | 8.07 ms | **0.32** (5/5, win) | 225,480 agree |
| dense/space | 1.83 ms | 857 MB/s | 5.62 ms | **0.33** (5/5, win) | 3.30 ms | **0.56** (5/5, win) | 7.74 ms | **0.24** (5/5, win) | 250,097 agree |

### Sparse matches

| row | clever-regex | throughput | Rust regex | ratio (rounds won) | PCRE2 JIT | ratio | PCRE2 | ratio | counts |
|---|---:|---:|---:|---|---:|---|---:|---|---|
| sparse/year | 374.2 us | 4,203 MB/s | 732.5 us | **0.53** (5/5, win) | 594.6 us | **0.63** (5/5, win) | 1.64 ms | **0.23** (5/5, win) | 1,571 agree |
| sparse/ing | 1.74 ms | 904 MB/s | 1.86 ms | **0.93** (5/5, win) | 2.48 ms | **0.70** (5/5, win) | 36.93 ms | **0.05** (5/5, win) | 3,088 agree |
| sparse/heading | 36.1 us | 43,589 MB/s | 38.6 us | **0.90** (3/5, win) | 41.5 us | **0.82** (3/5, win) | 1.29 ms | **0.03** (5/5, win) | 735 agree |

### No match

| row | clever-regex | throughput | Rust regex | ratio (rounds won) | PCRE2 JIT | ratio | PCRE2 | ratio | counts |
|---|---:|---:|---:|---|---:|---|---:|---|---|
| none/digits | 372.8 us | 4,220 MB/s | 712.7 us | **0.53** (5/5, win) | 605.2 us | **0.61** (5/5, win) | 1.70 ms | **0.22** (5/5, win) | 10 agree |
| none/random | 3.60 ms | 1,165 MB/s | 4.87 ms | **0.74** (5/5, win) | 3.12 ms | **1.15** (0/5, loss) | 8.75 ms | **0.41** (5/5, win) | 0 agree |
| none/ismatch | 3.66 ms | 1,146 MB/s | 4.85 ms | **0.75** (5/5, win) | 3.17 ms | **1.17** (0/5, loss) | 8.74 ms | **0.42** (5/5, win) | 0 agree |

### Every match with its span (find_iter)

| row | clever-regex | throughput | Rust regex | ratio (rounds won) | PCRE2 JIT | ratio | PCRE2 | ratio | counts |
|---|---:|---:|---:|---|---:|---|---:|---|---|
| spans/word | 3.92 ms | 402 MB/s | 9.15 ms | **0.43** (5/5, win) | 5.01 ms | **0.78** (5/5, win) | 9.78 ms | **0.40** (5/5, win) | 261,042 agree |
| spans/ident | 10.54 ms | 398 MB/s | 22.26 ms | **0.47** (5/5, win) | 13.83 ms | **0.76** (5/5, win) | 30.17 ms | **0.35** (5/5, win) | 653,064 agree |
| spans/email | 934.9 us | 4,486 MB/s | 1.23 ms | **0.74** (5/5, win) | 3.19 ms | **0.29** (5/5, win) | 49.66 ms | **0.02** (5/5, win) | 17,439 agree |
| spans/date | 584.1 us | 7,180 MB/s | 785.3 us | **0.75** (5/5, win) | 585.0 us | **0.99** (3/5, tie) | 17.74 ms | **0.03** (5/5, win) | 17,439 agree |
| spans/alt | 160.7 us | 9,787 MB/s | 166.3 us | **0.95** (5/5, tie) | 1.26 ms | **0.13** (5/5, win) | 792.9 us | **0.20** (5/5, win) | 2,022 agree |
| spans/heading | 38.4 us | 40,943 MB/s | 59.2 us | **0.64** (5/5, win) | 42.1 us | **0.90** (4/5, win) | 1.29 ms | **0.03** (5/5, win) | 735 agree |

### Capture groups

| row | clever-regex | throughput | Rust regex | ratio (rounds won) | PCRE2 JIT | ratio | PCRE2 | ratio | counts |
|---|---:|---:|---:|---|---:|---|---:|---|---|
| captures/date | 1.04 ms | 4,039 MB/s | 1.45 ms | **0.71** (5/5, win) | 617.8 us | **1.67** (0/5, loss) | 21.57 ms | **0.05** (5/5, win) | 17,439 agree |
| captures/kv | 4.90 ms | 856 MB/s | 9.09 ms | **0.53** (5/5, win) | 3.78 ms | **1.29** (0/5, loss) | 59.00 ms | **0.08** (5/5, win) | 52,317 agree |
| captures/email | 2.68 ms | 1,564 MB/s | 3.08 ms | **0.85** (5/5, win) | 3.15 ms | **0.85** (5/5, win) | 65.78 ms | **0.04** (5/5, win) | 17,439 agree |

### ReDoS: adversarial patterns, no match (n = haystack length)

| row | clever-regex | throughput | Rust regex | ratio (rounds won) | PCRE2 JIT | ratio | PCRE2 | ratio | counts |
|---|---:|---:|---:|---|---:|---|---:|---|---|
| redos/nested-20 | 8 ns | 2,500 MB/s | 14 ns | **0.57** (5/5, win) | 8 ns | **1.00** (0/5, tie) | 14 ns | **0.60** (5/5, win) | 0 agree |
| redos/nested-25 | 8 ns | 3,125 MB/s | 14 ns | **0.57** (5/5, win) | 8 ns | **1.00** (0/5, tie) | 14 ns | **0.62** (5/5, win) | 0 agree |
| redos/nested-30 | 8 ns | 3,750 MB/s | 15 ns | **0.53** (5/5, win) | 8 ns | **1.00** (0/5, tie) | 14 ns | **0.62** (5/5, win) | 0 agree |
| redos/nested-100 | 10 ns | 10,000 MB/s | 31 ns | **0.32** (5/5, win) | 8 ns | **1.25** (0/5, loss) | 14 ns | **0.71** (5/5, win) | 0 agree |
| redos/nested-1000 | 16 ns | 62,500 MB/s | 232 ns | **0.07** (5/5, win) | 21 ns | **0.76** (5/5, win) | 28 ns | **0.57** (5/5, win) | 0 agree |
| redos/nested-10000 | 91 ns | 109,890 MB/s | 2.2 us | **0.04** (5/5, win) | 161 ns | **0.53** (5/5, win) | 171 ns | **0.50** (5/5, win) | 0 agree |
| redos/alt-20 | 9 ns | 2,222 MB/s | 15 ns | **0.60** (5/5, win) | 7 ns | **1.29** (0/5, loss) | 13 ns | **0.69** (5/5, win) | 0 agree |
| redos/alt-30 | 9 ns | 3,333 MB/s | 15 ns | **0.60** (5/5, win) | 8 ns | **1.25** (0/5, loss) | 13 ns | **0.69** (5/5, win) | 0 agree |
| redos/alt-100 | 10 ns | 10,000 MB/s | 31 ns | **0.32** (5/5, win) | 8 ns | **1.25** (0/5, loss) | 14 ns | **0.71** (5/5, win) | 0 agree |
| redos/alt-10000 | 85 ns | 117,647 MB/s | 2.2 us | **0.04** (5/5, win) | 161 ns | **0.52** (5/5, win) | 171 ns | **0.50** (5/5, win) | 0 agree |
| redos/optional-20 | 11 ns | 1,818 MB/s | 12 ns | **0.92** (5/5, win) | 1.88 ms | **0.00** (5/5, win) | 24.39 ms | **0.00** (5/5, win) | 1 agree |
| redos/optional-25 | 12 ns | 2,083 MB/s | 14 ns | **0.92** (5/5, win) | 4.54 ms | match limit | 118.84 ms | match limit | 1 agree |
| redos/optional-30 | 13 ns | 2,308 MB/s | 15 ns | **0.88** (5/5, win) | 4.49 ms | match limit | 118.30 ms | match limit | 1 agree |
| redos/optional-100 | 30 ns | 3,333 MB/s | 34 ns | **0.88** (5/5, win) | 4.48 ms | match limit | 118.23 ms | match limit | 1 agree |

### Compilation

| row | clever-regex | throughput | Rust regex | ratio (rounds won) | PCRE2 JIT | ratio | PCRE2 | ratio | counts |
|---|---:|---:|---:|---|---:|---|---:|---|---|
| compile/literal | 708 ns |  | 1.6 us | **0.45** (5/5, win) | 1.5 us | **0.47** (5/5, win) | 208 ns | **3.40** (0/5, loss) | 1 agree |
| compile/email | 3.0 us |  | 7.5 us | **0.42** (5/5, win) | 2.1 us | **1.44** (0/5, loss) | 416 ns | **7.31** (0/5, loss) | 1 agree |
| compile/keywords | 5.4 us |  | 48.7 us | **0.11** (5/5, win) | 4.2 us | **1.29** (0/5, loss) | 1.0 us | **5.60** (0/5, loss) | 1 agree |

Against Rust regex: 54 wins, 1 ties, 0 losses (ratio below 0.95, within 5%, above 1.05).

## WebAssembly

The count and is_match rows on both wasm builds (Node 24, V8). "direct / LLVM" is the
paired ratio of the two.

| row | clever wasm --direct | clever wasm (LLVM) | direct / LLVM | native C |
|---|---:|---:|---|---:|
| literal/common | 1.14 ms | 280.6 us | **4.03** (0/5) | 136.8 us |
| literal/word | 753.4 us | 47.5 us | **15.60** (0/5) | 35.9 us |
| literal/rare | 728.3 us | 33.9 us | **20.86** (0/5) | 27.4 us |
| literal/phrase | 725.2 us | 37.2 us | **19.03** (0/5) | 31.3 us |
| literal/none | 701.2 us | 32.1 us | **21.37** (0/5) | 27.5 us |
| literal/ci | 761.1 us | 50.9 us | **14.62** (0/5) | 47.2 us |
| literal/code | 2.02 ms | 101.2 us | **19.87** (0/5) | 84.4 us |
| alt/3 | 18.91 ms | 11.12 ms | **1.70** (0/5) | 148.5 us |
| alt/10 | 25.74 ms | 14.94 ms | **1.73** (0/5) | 197.8 us |
| alt/keywords | 73.24 ms | 44.94 ms | **1.64** (0/5) | 1.95 ms |
| alt/ci | 51.40 ms | 29.98 ms | **1.70** (0/5) | 505.5 us |
| extract/email | 2.67 ms | 1.49 ms | **1.79** (0/5) | 877.2 us |
| extract/url | 3.03 ms | 897.9 us | **3.38** (0/5) | 681.5 us |
| extract/ipv4 | 18.88 ms | 4.89 ms | **3.87** (0/5) | 3.42 ms |
| extract/date | 2.48 ms | 822.8 us | **3.03** (0/5) | 560.0 us |
| extract/timestamp | 2.76 ms | 1.01 ms | **2.67** (0/5) | 670.8 us |
| extract/hex | 2.58 ms | 464.5 us | **5.63** (0/5) | 356.9 us |
| extract/ident | 11.68 ms | 9.21 ms | **1.26** (0/5) | 7.79 ms |
| extract/json-key | 4.33 ms | 2.93 ms | **1.48** (0/5) | 1.69 ms |
| extract/number | 10.49 ms | 5.00 ms | **2.12** (0/5) | 4.06 ms |
| dense/word | 3.73 ms | 2.98 ms | **1.25** (0/5) | 2.71 ms |
| dense/lower | 3.60 ms | 2.82 ms | **1.27** (0/5) | 2.54 ms |
| dense/space | 3.01 ms | 2.12 ms | **1.41** (0/5) | 1.83 ms |
| sparse/year | 1.48 ms | 401.7 us | **3.75** (0/5) | 374.2 us |
| sparse/ing | 2.93 ms | 2.89 ms | **1.01** (0/5) | 1.74 ms |
| sparse/heading | 418.9 us | 51.3 us | **8.28** (0/5) | 36.1 us |
| none/digits | 1.49 ms | 388.0 us | **3.81** (0/5) | 372.8 us |
| none/random | 7.43 ms | 4.70 ms | **1.58** (0/5) | 3.60 ms |
| none/ismatch | 7.08 ms | 4.67 ms | **1.52** (0/5) | 3.66 ms |
| redos/nested-20 | 44 ns | 35 ns | **1.29** (0/5) | 8 ns |
| redos/nested-25 | 44 ns | 33 ns | **1.33** (0/5) | 8 ns |
| redos/nested-30 | 43 ns | 33 ns | **1.30** (0/5) | 8 ns |
| redos/nested-100 | 66 ns | 33 ns | **2.00** (0/5) | 10 ns |
| redos/nested-1000 | 257 ns | 40 ns | **6.42** (0/5) | 16 ns |
| redos/nested-10000 | 2.2 us | 114 ns | **18.94** (0/5) | 91 ns |
| redos/alt-20 | 43 ns | 33 ns | **1.30** (0/5) | 9 ns |
| redos/alt-30 | 43 ns | 33 ns | **1.30** (0/5) | 9 ns |
| redos/alt-100 | 66 ns | 33 ns | **2.00** (0/5) | 10 ns |
| redos/alt-10000 | 2.1 us | 114 ns | **18.80** (0/5) | 85 ns |
| redos/optional-20 | 37 ns | 35 ns | **1.06** (0/5) | 11 ns |
| redos/optional-25 | 39 ns | 37 ns | **1.06** (0/5) | 12 ns |
| redos/optional-30 | 40 ns | 38 ns | **1.05** (0/5) | 13 ns |
| redos/optional-100 | 71 ns | 62 ns | **1.11** (0/5) | 30 ns |

## Where clever-regex does not win, and why

- **`spans/alt`** (`Clever|Rust|Lean`, every span; a tie at 0.95): Teddy's scan over the
  prose between matches; Rust's Teddy is as fast here. Counting the same matches
  (`alt/3`) is 0.87.
- **PCRE2's JIT on short structured matches** (timestamps, JSON keys, numbers, two captures
  rows): a JIT-compiled backtracker that succeeds where it starts does less per match than
  a lazy DFA's forward scan (and a reverse one, or a captures engine, after it).
- **The shortest ReDoS haystacks against PCRE2** (7–8 ns against 8–10 ns): a JIT-compiled
  first-byte check; clever-regex's search entry costs about 270 instructions.
- **WebAssembly**: the lowering of vector table lookups and the scalarized vectors of the
  direct emitter (above) are the Clever compiler's, not the engine's.

## Tried and rejected

- **Switching an ineffective prefilter off** (by average skip): IPv4 extraction 1.07 →
  1.63 in round 1; pausing it for 8 KiB instead was as bad. The DFA uses its prefilter at
  every start state; round 2 made the IPv4 candidates fewer instead.
- **A 4-byte Teddy fingerprint for 8 literals or fewer**: 3 bytes took alt/3 from 1.13 to
  0.93 (then 0.85 with the tables loaded once per search).
- **Re-arming the prefilter at every match restart while keeping the switch-off**: IPv4
  1.24.
- **Teddy's candidate lanes as a bit mask (`laneMask`, `ctz`)** instead of a loop over 16
  lanes (round 2): fewer instructions on `alt/keywords`, but clang then spilled the tables
  of the scan loop and `alt/10` was 6–13% slower; also with the scan and the verification
  in separate loops. The lane loop stays.
- **The reverse inner prefix's DFA loop with the hot loop's unchecked table load**: no
  change on `spans/email` (the cost is the search's setup); the class-run prefix replaced
  that DFA for the common case instead.
- **A law for `findLastByte`'s lane (`63 - clz(m)`)**: its bit-blasting passed 6 GB; not
  added.
