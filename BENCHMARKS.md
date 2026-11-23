# Benchmarks

clever-regex against Rust `regex` 1.13.2 and PCRE2 10.49 (its JIT and its interpreter), in
process, on one machine, in two suites: the bytes suite (`regex::bytes` with Unicode off,
55 rows, as in rounds 1 and 2) and the Unicode suite (`regex::Regex`, Unicode on, on UTF-8
text; 47 rows, new in round 3); and clever-regex's two WebAssembly builds in Node. The
numbers are round 3: the code of commit `eb4e80b` (`src/` tree `26f0fdd`), raw log
`bench/results/round3-2026-11-23.txt`. Round 2 (raw log
`bench/results/round2-2026-11-23.txt`) is compared row by row below. `bench/run.sh`
reproduces a run; `bench/report.py LOG [--vs EARLIER-LOG]` makes these tables from it.

**Summary.**

- **Bytes suite, against Rust regex: 53 wins, 2 ties, 0 losses** over 55 rows (round 2: 54
  wins, 1 tie; ratio = clever-regex's time / Rust's, the median of 5 paired rounds; within
  5% of 1 is a tie).
  - Literals 0.85–0.89, case-insensitive 0.32; literal sets 0.50–0.91 and the tie `alt/10`;
    structured extraction 9 of 9 rows, 0.56–0.91; dense matches 0.34–0.39; sparse 0.55–0.88;
    no match 0.56–0.72; every span of `find_iter` 0.44–0.77 and the tie `spans/alt`;
    captures 0.56–0.93; ReDoS 0.04–0.86; compilation 0.13–0.51.
  - The ties: `alt/10` (0.96, a win at 0.92 in round 2) and `spans/alt` (0.96, a tie at 0.95
    in round 2), both Teddy scans of prose, both faster in 5 of 5 rounds: below, "Where
    clever-regex does not win".
- **Unicode suite, against Rust regex: 46 wins, 1 tie, 0 losses** over 47 rows.
  - Literals in Russian, Chinese, Greek and English 0.79–0.86; Unicode case-insensitive
    literals and sets 0.42–0.93 (`(?i)Шерлок|Холмс|Ватсон|Мориарти` 0.60); literal sets
    0.65–0.87.
  - Runs of a Unicode class (`\w+`, `\p{L}+`, `\s+`, `\S+`, `.`) 0.53–0.75, scripts and
    `\d+` 0.72–0.94; every span of `\w+` 0.50–0.55.
  - Unicode word boundaries 0.13–0.17: Rust's lazy DFA quits at the first non-ASCII byte
    when a pattern has a Unicode `\b`, and a slower engine finishes (`\b\w+\b`: 108 ms
    against 16 ms); clever-regex's lazy DFA answers Unicode `\b` itself.
  - `\p{Emoji_Presentation}` 0.04 (a search for its leading bytes); captures 0.90–0.94;
    ReDoS shapes with `\w` 0.05–0.38; compilation of Unicode classes 0.08–0.46.
  - The tie: `u/extract/date` (0.96, faster in 5 of 5 rounds), like `u/extract/email`
    (0.95): one memchr scan of `-` or `@` at 58–64 GB/s is nearly all the work of both
    engines.
- **What round 3 changed** (docs/DESIGN.md has the details): Unicode mode (generated tables,
  UTF-8 automata, the lazy DFA's Unicode word boundaries); Unicode class runs answered per
  character from a BMP bitmap; UTF-8-aware prefilters (rare bytes past ASCII from memchr's
  ranking, multi-byte literals spliced, Teddy fingerprints on continuation bytes and buckets
  by first byte, case variants staged for Teddy, a case-insensitive string after a short
  lead, the leading bytes of symbol and emoji classes); a required byte checked once per
  search; byte-class refinement in O(range) and the forward UTF-8 trie reused for the
  reverse NFA (Unicode `\w+` compiles in 47 µs, Rust's in 103 µs); a literal counted with
  one setup (the literal rows 4–6% faster than round 2's code); each strategy called
  directly when no match can be empty, and `findAt` an inline dispatch (per-call cost).
- **Against round 2, on the bytes rows.** Round 2's code and round 3's, built the same way
  and run alternately on the same host (2 rounds, all 55 rows, clever-regex only; per-row
  noise about ±5%): 28 rows within 3%, 8 faster (the literal rows 4–6%: a literal counted
  with one setup), and 19 slower by 3–15%. Compilation is 4–15% slower (the parser and
  compiler now handle Unicode classes, scopes and modes); the Teddy rows `alt/keywords`,
  `alt/10`, `spans/alt`, `alt/ci` 3–7% (below, "Where clever-regex does not win");
  `spans/ident` and `spans/word` 6–9%; `sparse/year`, `extract/url`, `extract/number`,
  `none/digits`, three ReDoS rows and three captures and spans rows 3–10%. Round 3's
  strategies sit on the same search paths, and each adds a test or a few instructions per
  call; making `findAt` an inline dispatch took the slower rows from 29 to 19. Against Rust
  each of these rows keeps its round 2 verdict except `alt/10`, a win then (0.92) and a tie
  now (0.96).
- **ReDoS.** Every engine of clever-regex is linear: on `^(a?){n}a{n}$` PCRE2's JIT takes
  1.9 ms at n = 20 and stops at its match limit from n = 25 (4.5 ms, no answer), its
  interpreter 24 ms and 118 ms; clever-regex takes 11 to 30 ns, Rust 16 to 35 ns. On
  `(a+)+b` and `(a|aa)+b` over 10,000 bytes clever-regex answers in 89–91 ns (the required
  `b` is looked for first), Rust regex in 2.3–2.4 µs, PCRE2 in 161–171 ns.
- **Against PCRE2's JIT,** a backtracker compiled to machine code: clever-regex wins most
  rows of both suites (literals, literal sets, case-insensitive search, dense matches, runs,
  Unicode classes, everything that backtracks). PCRE2's JIT is faster on six bytes
  extraction and captures rows (1.13–1.74), random bytes without a match (1.17),
  `spans/heading` (1.17), the shortest ReDoS haystacks (7–8 ns against 9–10 ns), `u/ci/ru`
  (2.19) and `u/extract/suffix` (1.59), and on four Unicode rows where it counts other
  matches (below). It compiles faster but for literals, Unicode classes 1.6–46× (562×
  without the JIT): it builds no automaton, and tests a class's property at match time.
- **WebAssembly.** The LLVM route runs the rows bound by an automaton or the run tables at
  0.9–1.7× native time in both suites and the literal rows at 1.2–1.6×, but the Teddy rows
  22–74× slower: Clever lowers `lookup16` (NEON `TBL`, which Teddy uses) to a loop over the
  lanes on the wasm C route, not to `i8x16.swizzle`. The direct emitter scalarizes every
  vector operation: the literal rows are 6–24× slower than through LLVM, the rows bound by a
  DFA or the run tables 1.0–1.6×.

## Round 2 → round 3

clever-regex's time and its ratio to Rust regex in each round, on the bytes rows
(`bench/report.py bench/results/round3-2026-11-23.txt --vs
bench/results/round2-2026-11-23.txt`). The two runs were hours apart, at other loads: see
"Against round 2" above for the same-host comparison of the code.

| row | clever-regex before | now | ratio to Rust before | now |
|---|---:|---:|---|---|
| literal/common | 136.8 us | 143.4 us | **0.90** (win) | **0.89** (win) |
| literal/word | 35.9 us | 35.0 us | **0.88** (win) | **0.86** (win) |
| literal/rare | 27.4 us | 26.2 us | **0.91** (win) | **0.87** (win) |
| literal/phrase | 31.3 us | 28.0 us | **0.90** (win) | **0.85** (win) |
| literal/none | 27.5 us | 26.0 us | **0.94** (win) | **0.88** (win) |
| literal/ci | 47.2 us | 45.5 us | **0.32** (win) | **0.32** (win) |
| literal/code | 84.4 us | 79.6 us | **0.92** (win) | **0.88** (win) |
| alt/3 | 148.5 us | 153.5 us | **0.87** (win) | **0.91** (win) |
| alt/10 | 197.8 us | 207.9 us | **0.92** (win) | **0.96** (tie) |
| alt/keywords | 1.95 ms | 2.07 ms | **0.49** (win) | **0.50** (win) |
| alt/ci | 505.5 us | 523.8 us | **0.67** (win) | **0.69** (win) |
| extract/email | 877.2 us | 936.0 us | **0.68** (win) | **0.74** (win) |
| extract/url | 681.5 us | 768.2 us | **0.71** (win) | **0.81** (win) |
| extract/ipv4 | 3.42 ms | 3.45 ms | **0.74** (win) | **0.75** (win) |
| extract/date | 560.0 us | 562.2 us | **0.71** (win) | **0.68** (win) |
| extract/timestamp | 670.8 us | 683.5 us | **0.84** (win) | **0.85** (win) |
| extract/hex | 356.9 us | 363.5 us | **0.79** (win) | **0.77** (win) |
| extract/ident | 7.79 ms | 8.09 ms | **0.54** (win) | **0.56** (win) |
| extract/json-key | 1.69 ms | 1.74 ms | **0.92** (win) | **0.91** (win) |
| extract/number | 4.06 ms | 3.70 ms | **0.71** (win) | **0.64** (win) |
| dense/word | 2.71 ms | 2.74 ms | **0.40** (win) | **0.39** (win) |
| dense/lower | 2.54 ms | 2.52 ms | **0.40** (win) | **0.39** (win) |
| dense/space | 1.83 ms | 1.91 ms | **0.33** (win) | **0.34** (win) |
| sparse/year | 374.2 us | 435.9 us | **0.53** (win) | **0.55** (win) |
| sparse/ing | 1.74 ms | 1.74 ms | **0.93** (win) | **0.88** (win) |
| sparse/heading | 36.1 us | 34.7 us | **0.90** (win) | **0.85** (win) |
| none/digits | 372.8 us | 420.5 us | **0.53** (win) | **0.56** (win) |
| none/random | 3.60 ms | 3.64 ms | **0.74** (win) | **0.70** (win) |
| none/ismatch | 3.66 ms | 3.71 ms | **0.75** (win) | **0.72** (win) |
| spans/word | 3.92 ms | 4.12 ms | **0.43** (win) | **0.44** (win) |
| spans/ident | 10.54 ms | 11.59 ms | **0.47** (win) | **0.51** (win) |
| spans/email | 934.9 us | 942.1 us | **0.74** (win) | **0.74** (win) |
| spans/date | 584.1 us | 623.5 us | **0.75** (win) | **0.77** (win) |
| spans/alt | 160.7 us | 169.3 us | **0.95** (tie) | **0.96** (tie) |
| spans/heading | 38.4 us | 49.2 us | **0.64** (win) | **0.76** (win) |
| captures/date | 1.04 ms | 1.08 ms | **0.71** (win) | **0.69** (win) |
| captures/kv | 4.90 ms | 5.27 ms | **0.53** (win) | **0.56** (win) |
| captures/email | 2.68 ms | 2.88 ms | **0.85** (win) | **0.93** (win) |
| redos/nested-20 | 8 ns | 9 ns | **0.57** (win) | **0.53** (win) |
| redos/nested-25 | 8 ns | 9 ns | **0.57** (win) | **0.53** (win) |
| redos/nested-30 | 8 ns | 9 ns | **0.53** (win) | **0.50** (win) |
| redos/nested-100 | 10 ns | 10 ns | **0.32** (win) | **0.29** (win) |
| redos/nested-1000 | 16 ns | 17 ns | **0.07** (win) | **0.07** (win) |
| redos/nested-10000 | 91 ns | 91 ns | **0.04** (win) | **0.04** (win) |
| redos/alt-20 | 9 ns | 9 ns | **0.60** (win) | **0.56** (win) |
| redos/alt-30 | 9 ns | 9 ns | **0.60** (win) | **0.53** (win) |
| redos/alt-100 | 10 ns | 10 ns | **0.32** (win) | **0.29** (win) |
| redos/alt-10000 | 85 ns | 89 ns | **0.04** (win) | **0.04** (win) |
| redos/optional-20 | 11 ns | 11 ns | **0.92** (win) | **0.69** (win) |
| redos/optional-25 | 12 ns | 12 ns | **0.92** (win) | **0.71** (win) |
| redos/optional-30 | 13 ns | 13 ns | **0.88** (win) | **0.72** (win) |
| redos/optional-100 | 30 ns | 30 ns | **0.88** (win) | **0.86** (win) |
| compile/literal | 708 ns | 792 ns | **0.45** (win) | **0.51** (win) |
| compile/email | 3.0 us | 3.4 us | **0.42** (win) | **0.44** (win) |
| compile/keywords | 5.4 us | 6.3 us | **0.11** (win) | **0.13** (win) |

Verdicts before → now: tie → tie: 1, win → tie: 1, win → win: 53.

## Method

- **Engines.** clever-regex: `dist`-style C (`clever c`, `CLEVER_TV=strict`) compiled with
  clang `-O3 -mcpu=native` into `bench/c/bench.c`, one program and one workspace per row;
  flags 0 in the bytes suite, 96 (Unicode and UTF-8 mode: `regex::Regex`'s semantics) in the
  Unicode suite. PCRE2: Homebrew's 10.49 (prebuilt), `pcre2_match` and `pcre2_jit_match` in
  the same process; no UTF mode in the bytes suite, `PCRE2_UTF | PCRE2_UCP` in the Unicode
  suite (the subject checked as UTF-8 once, then `PCRE2_NO_UTF_CHECK`; after an empty match
  the iteration advances one character). Rust: `bench/rust` with `regex` = 1.13.2,
  `regex::bytes` with `unicode(false)` in the bytes suite, `regex::Regex::new` on `&str` in
  the Unicode suite (the corpus checked as UTF-8 once, untimed), `--release`, `-C
  target-cpu=native`, LTO, one codegen unit. Wasm: `clever wasm --direct` and `clever wasm`
  (LLVM, `-msimd128`) in Node 24, with the same flags.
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
  workspace, which Rust's `Regex::new` does not build either). PCRE2 iterates as pcre2demo.c
  does.
- **Agreement.** Every row's match count (and for captures and spans rows the checksum of
  the spans) agrees between clever-regex and Rust regex in both suites, and with PCRE2 on
  every bytes row where PCRE2 answers. On 9 Unicode rows PCRE2 counts other matches (marked
  "PCRE2 count differs"): its UCP `\w` is `\p{L}\p{N}\p{Mn}\p{Pc}`, where Rust's (and
  clever-regex's) is Alphabetic, every mark, `\p{Nd}`, `\p{Pc}` and Join_Control, its `\b`
  follows its `\w`, and its script data is its own. Its times there are for other work.
- **Host.** Apple M5 Max (18 cores), macOS 27.3, one thread. The run held the host lock
  (`tools/heavy.sh`) for 11 minutes, started once the 1-minute load average was below 6
  (3.0), and stayed at 2.8–3.1. Paired ratios absorb most of the host's state, not all: in a
  run an hour earlier (code `fa92f30`) the literal rows' ratios were 0.69–0.88 and
  `spans/heading` 0.66.
- **Corpora** (`bench/corpus.py`, SHA-256 in the log): `prose`, 1.5 MiB of the Markdown of
  cleverlang `2dc97bc7`; `code`, 4 MiB of its `.clv` and `.lean` sources; `json`, 2 MiB of
  its JSON; `logs`, 4 MiB of seeded synthetic web-server logs; `random`, 4 MiB of seeded
  random bytes (all as in round 2). New: `uni`, 4 MiB of seeded synthetic multilingual text
  (sentences of common words of English, Russian, Greek, Chinese, Japanese, Hindi, Arabic
  and accented Latin, with native digits, emoji, dates and e-mail addresses), and `ru` and
  `zh`, 2 MiB of Russian and of Chinese made the same way. **These three are synthetic:**
  the words are real, the sentences are not, so word lengths and letter frequencies are
  those of each language's common words, not of its prose.

## Results

### Bytes suite (`regex::bytes`, Unicode off; PCRE2 without UTF)

| row | clever-regex | throughput | Rust regex | ratio (rounds won) | PCRE2 JIT | ratio | PCRE2 | ratio | counts |
|---|---:|---:|---:|---|---:|---|---:|---|---|
| literal/common | 143.4 us | 10,967 MB/s | 164.8 us | **0.89** (5/5, win) | 252.2 us | **0.54** (5/5, win) | 2.40 ms | **0.06** (5/5, win) | 12,775 agree |
| literal/word | 35.0 us | 44,993 MB/s | 40.8 us | **0.86** (5/5, win) | 42.7 us | **0.81** (5/5, win) | 136.8 us | **0.26** (5/5, win) | 983 agree |
| literal/rare | 26.2 us | 60,012 MB/s | 31.8 us | **0.87** (5/5, win) | 28.7 us | **0.92** (4/5, win) | 87.0 us | **0.30** (5/5, win) | 0 agree |
| literal/phrase | 28.0 us | 56,174 MB/s | 34.8 us | **0.85** (5/5, win) | 59.1 us | **0.48** (5/5, win) | 2.09 ms | **0.01** (5/5, win) | 12 agree |
| literal/none | 26.0 us | 60,593 MB/s | 29.5 us | **0.88** (5/5, win) | 28.5 us | **0.91** (5/5, win) | 60.1 us | **0.43** (5/5, win) | 0 agree |
| literal/ci | 45.5 us | 34,568 MB/s | 146.4 us | **0.32** (5/5, win) | 67.2 us | **0.67** (5/5, win) | 372.1 us | **0.12** (5/5, win) | 774 agree |
| literal/code | 79.6 us | 52,676 MB/s | 92.6 us | **0.88** (5/5, win) | 183.1 us | **0.43** (5/5, win) | 1.66 ms | **0.05** (5/5, win) | 58 agree |
| alt/3 | 153.5 us | 10,249 MB/s | 168.7 us | **0.91** (5/5, win) | 1.26 ms | **0.12** (5/5, win) | 800.0 us | **0.19** (5/5, win) | 2,022 agree |
| alt/10 | 207.9 us | 7,566 MB/s | 216.7 us | **0.96** (5/5, tie) | 2.81 ms | **0.07** (5/5, win) | 21.74 ms | **0.01** (5/5, win) | 3,372 agree |
| alt/keywords | 2.07 ms | 2,028 MB/s | 4.12 ms | **0.50** (5/5, win) | 10.22 ms | **0.20** (5/5, win) | 40.81 ms | **0.05** (5/5, win) | 35,645 agree |
| alt/ci | 523.8 us | 8,008 MB/s | 759.8 us | **0.69** (5/5, win) | 3.40 ms | **0.15** (5/5, win) | 13.55 ms | **0.04** (5/5, win) | 9,663 agree |
| extract/email | 936.0 us | 4,481 MB/s | 1.27 ms | **0.74** (5/5, win) | 3.24 ms | **0.30** (5/5, win) | 49.94 ms | **0.02** (5/5, win) | 17,439 agree |
| extract/url | 768.2 us | 5,460 MB/s | 941.1 us | **0.81** (5/5, win) | 556.5 us | **1.38** (0/5, loss) | 1.27 ms | **0.60** (5/5, win) | 17,439 agree |
| extract/ipv4 | 3.45 ms | 1,214 MB/s | 4.61 ms | **0.75** (5/5, win) | 4.65 ms | **0.74** (5/5, win) | 19.28 ms | **0.18** (5/5, win) | 17,439 agree |
| extract/date | 562.2 us | 7,460 MB/s | 825.0 us | **0.68** (5/5, win) | 560.4 us | **0.99** (4/5, tie) | 17.74 ms | **0.03** (5/5, win) | 17,439 agree |
| extract/timestamp | 683.5 us | 6,137 MB/s | 796.6 us | **0.85** (5/5, win) | 389.2 us | **1.74** (0/5, loss) | 15.35 ms | **0.04** (5/5, win) | 17,439 agree |
| extract/hex | 363.5 us | 11,540 MB/s | 476.1 us | **0.77** (5/5, win) | 350.7 us | **1.01** (1/5, tie) | 3.62 ms | **0.10** (5/5, win) | 17,439 agree |
| extract/ident | 8.09 ms | 518 MB/s | 14.42 ms | **0.56** (5/5, win) | 12.96 ms | **0.63** (5/5, win) | 29.10 ms | **0.29** (5/5, win) | 653,064 agree |
| extract/json-key | 1.74 ms | 1,205 MB/s | 1.92 ms | **0.91** (5/5, win) | 1.10 ms | **1.51** (0/5, loss) | 2.78 ms | **0.62** (5/5, win) | 32,638 agree |
| extract/number | 3.70 ms | 567 MB/s | 5.63 ms | **0.64** (5/5, win) | 3.21 ms | **1.13** (0/5, loss) | 9.51 ms | **0.38** (5/5, win) | 170,863 agree |
| dense/word | 2.74 ms | 575 MB/s | 6.97 ms | **0.39** (5/5, win) | 4.53 ms | **0.60** (5/5, win) | 9.10 ms | **0.30** (5/5, win) | 261,042 agree |
| dense/lower | 2.52 ms | 624 MB/s | 6.49 ms | **0.39** (5/5, win) | 3.67 ms | **0.69** (5/5, win) | 8.07 ms | **0.32** (5/5, win) | 225,480 agree |
| dense/space | 1.91 ms | 823 MB/s | 5.65 ms | **0.34** (5/5, win) | 3.37 ms | **0.56** (5/5, win) | 7.80 ms | **0.25** (5/5, win) | 250,097 agree |
| sparse/year | 435.9 us | 3,608 MB/s | 798.2 us | **0.55** (5/5, win) | 596.0 us | **0.72** (5/5, win) | 1.64 ms | **0.27** (5/5, win) | 1,571 agree |
| sparse/ing | 1.74 ms | 905 MB/s | 1.98 ms | **0.88** (5/5, win) | 2.53 ms | **0.70** (5/5, win) | 36.65 ms | **0.05** (5/5, win) | 3,088 agree |
| sparse/heading | 34.7 us | 45,316 MB/s | 41.2 us | **0.85** (4/5, win) | 41.8 us | **0.83** (5/5, win) | 1.29 ms | **0.03** (5/5, win) | 735 agree |
| none/digits | 420.5 us | 3,740 MB/s | 754.8 us | **0.56** (5/5, win) | 604.1 us | **0.70** (5/5, win) | 1.69 ms | **0.25** (5/5, win) | 10 agree |
| none/random | 3.64 ms | 1,154 MB/s | 5.15 ms | **0.70** (5/5, win) | 3.18 ms | **1.17** (0/5, loss) | 8.82 ms | **0.41** (5/5, win) | 0 agree |
| none/ismatch | 3.71 ms | 1,131 MB/s | 5.16 ms | **0.72** (5/5, win) | 3.15 ms | **1.17** (0/5, loss) | 8.75 ms | **0.43** (5/5, win) | 0 agree |
| spans/word | 4.12 ms | 382 MB/s | 9.39 ms | **0.44** (5/5, win) | 5.02 ms | **0.83** (5/5, win) | 9.80 ms | **0.42** (5/5, win) | 261,042 agree |
| spans/ident | 11.59 ms | 362 MB/s | 22.61 ms | **0.51** (5/5, win) | 14.00 ms | **0.83** (5/5, win) | 30.04 ms | **0.39** (5/5, win) | 653,064 agree |
| spans/email | 942.1 us | 4,452 MB/s | 1.26 ms | **0.74** (5/5, win) | 3.16 ms | **0.30** (5/5, win) | 49.29 ms | **0.02** (5/5, win) | 17,439 agree |
| spans/date | 623.5 us | 6,727 MB/s | 817.2 us | **0.77** (5/5, win) | 584.7 us | **1.05** (0/5, tie) | 17.62 ms | **0.03** (5/5, win) | 17,439 agree |
| spans/alt | 169.3 us | 9,289 MB/s | 175.7 us | **0.96** (5/5, tie) | 1.26 ms | **0.13** (5/5, win) | 788.5 us | **0.21** (5/5, win) | 2,022 agree |
| spans/heading | 49.2 us | 31,936 MB/s | 64.5 us | **0.76** (5/5, win) | 42.4 us | **1.17** (2/5, loss) | 1.29 ms | **0.04** (5/5, win) | 735 agree |
| captures/date | 1.08 ms | 3,872 MB/s | 1.58 ms | **0.69** (5/5, win) | 622.9 us | **1.73** (0/5, loss) | 21.58 ms | **0.05** (5/5, win) | 17,439 agree |
| captures/kv | 5.27 ms | 795 MB/s | 9.44 ms | **0.56** (5/5, win) | 3.80 ms | **1.38** (0/5, loss) | 58.81 ms | **0.09** (5/5, win) | 52,317 agree |
| captures/email | 2.88 ms | 1,457 MB/s | 3.09 ms | **0.93** (5/5, win) | 3.18 ms | **0.91** (5/5, win) | 65.28 ms | **0.04** (5/5, win) | 17,439 agree |
| redos/nested-20 | 9 ns | 2,222 MB/s | 17 ns | **0.53** (5/5, win) | 8 ns | **1.12** (0/5, loss) | 14 ns | **0.69** (5/5, win) | 0 agree |
| redos/nested-25 | 9 ns | 2,778 MB/s | 17 ns | **0.53** (5/5, win) | 8 ns | **1.12** (0/5, loss) | 14 ns | **0.64** (5/5, win) | 0 agree |
| redos/nested-30 | 9 ns | 3,333 MB/s | 18 ns | **0.50** (5/5, win) | 8 ns | **1.12** (0/5, loss) | 14 ns | **0.64** (5/5, win) | 0 agree |
| redos/nested-100 | 10 ns | 10,000 MB/s | 36 ns | **0.29** (5/5, win) | 9 ns | **1.22** (0/5, loss) | 14 ns | **0.71** (5/5, win) | 0 agree |
| redos/nested-1000 | 17 ns | 58,824 MB/s | 250 ns | **0.07** (5/5, win) | 21 ns | **0.77** (5/5, win) | 28 ns | **0.57** (5/5, win) | 0 agree |
| redos/nested-10000 | 91 ns | 109,890 MB/s | 2.3 us | **0.04** (5/5, win) | 161 ns | **0.54** (5/5, win) | 170 ns | **0.51** (5/5, win) | 0 agree |
| redos/alt-20 | 9 ns | 2,222 MB/s | 16 ns | **0.56** (5/5, win) | 8 ns | **1.25** (0/5, loss) | 13 ns | **0.69** (5/5, win) | 0 agree |
| redos/alt-30 | 9 ns | 3,333 MB/s | 18 ns | **0.53** (5/5, win) | 7 ns | **1.29** (0/5, loss) | 13 ns | **0.69** (5/5, win) | 0 agree |
| redos/alt-100 | 10 ns | 10,000 MB/s | 35 ns | **0.29** (5/5, win) | 8 ns | **1.25** (0/5, loss) | 14 ns | **0.71** (5/5, win) | 0 agree |
| redos/alt-10000 | 89 ns | 112,360 MB/s | 2.4 us | **0.04** (5/5, win) | 161 ns | **0.53** (5/5, win) | 171 ns | **0.50** (5/5, win) | 0 agree |
| redos/optional-20 | 11 ns | 1,818 MB/s | 16 ns | **0.69** (5/5, win) | 1.88 ms | **0.00** (5/5, win) | 24.37 ms | **0.00** (5/5, win) | 1 agree |
| redos/optional-25 | 12 ns | 2,083 MB/s | 17 ns | **0.71** (5/5, win) | 4.49 ms | match limit | 119.75 ms | match limit | 1 agree |
| redos/optional-30 | 13 ns | 2,308 MB/s | 18 ns | **0.72** (5/5, win) | 4.55 ms | match limit | 118.81 ms | match limit | 1 agree |
| redos/optional-100 | 30 ns | 3,333 MB/s | 35 ns | **0.86** (5/5, win) | 4.50 ms | match limit | 117.91 ms | match limit | 1 agree |
| compile/literal | 792 ns |  | 1.6 us | **0.51** (5/5, win) | 1.5 us | **0.53** (5/5, win) | 208 ns | **3.81** (0/5, loss) | 1 agree |
| compile/email | 3.4 us |  | 7.7 us | **0.44** (5/5, win) | 2.1 us | **1.62** (0/5, loss) | 416 ns | **8.61** (0/5, loss) | 1 agree |
| compile/keywords | 6.3 us |  | 48.6 us | **0.13** (5/5, win) | 4.2 us | **1.51** (0/5, loss) | 916 ns | **6.91** (0/5, loss) | 1 agree |

### Unicode suite (`regex::Regex`; clever-regex flags 96; PCRE2 `UTF | UCP`)

| row | clever-regex | throughput | Rust regex | ratio (rounds won) | PCRE2 JIT | ratio | PCRE2 | ratio | counts |
|---|---:|---:|---:|---|---:|---|---:|---|---|
| u/literal/ru | 35.2 us | 59,565 MB/s | 41.2 us | **0.86** (5/5, win) | 64.0 us | **0.55** (5/5, win) | 8.95 ms | **0.00** (5/5, win) | 24 agree |
| u/literal/zh | 76.5 us | 27,429 MB/s | 97.2 us | **0.79** (5/5, win) | 107.8 us | **0.71** (5/5, win) | 1.56 ms | **0.05** (5/5, win) | 4,800 agree |
| u/literal/el | 83.7 us | 50,106 MB/s | 99.5 us | **0.84** (5/5, win) | 98.9 us | **0.84** (5/5, win) | 2.25 ms | **0.04** (5/5, win) | 1,052 agree |
| u/literal/en | 70.0 us | 59,919 MB/s | 81.8 us | **0.86** (5/5, win) | 102.4 us | **0.68** (5/5, win) | 224.8 us | **0.31** (5/5, win) | 12 agree |
| u/literal/none | 69.6 us | 60,241 MB/s | 81.5 us | **0.85** (5/5, win) | 94.1 us | **0.74** (5/5, win) | 4.55 ms | **0.02** (5/5, win) | 0 agree |
| u/ci/en | 167.0 us | 25,122 MB/s | 399.0 us | **0.42** (5/5, win) | 1.89 ms | **0.09** (5/5, win) | 2.72 ms | **0.06** (5/5, win) | 1,749 agree |
| u/ci/ru | 201.3 us | 10,419 MB/s | 236.7 us | **0.86** (5/5, win) | 92.8 us | **2.19** (0/5, loss) | 11.88 ms | **0.02** (5/5, win) | 2,293 agree |
| u/ci/el | 336.5 us | 12,464 MB/s | 364.6 us | **0.93** (5/5, win) | 1.67 ms | **0.20** (5/5, win) | 4.72 ms | **0.07** (5/5, win) | 1,042 agree |
| u/ci/alt | 472.6 us | 8,874 MB/s | 594.5 us | **0.80** (5/5, win) | 2.80 ms | **0.17** (5/5, win) | 5.41 ms | **0.09** (5/5, win) | 5,291 agree |
| u/ci/alt-ru | 774.4 us | 2,708 MB/s | 1.31 ms | **0.60** (5/5, win) | 3.91 ms | **0.20** (5/5, win) | 30.48 ms | **0.03** (5/5, win) | 8,747 agree |
| u/alt/ru | 286.9 us | 7,309 MB/s | 465.1 us | **0.65** (5/5, win) | 1.41 ms | **0.21** (5/5, win) | 22.14 ms | **0.01** (5/5, win) | 10,959 agree |
| u/alt/mixed | 413.4 us | 10,146 MB/s | 478.0 us | **0.87** (5/5, win) | 2.10 ms | **0.20** (5/5, win) | 25.57 ms | **0.02** (5/5, win) | 5,193 agree |
| u/word/uni | 7.57 ms | 554 MB/s | 14.00 ms | **0.54** (5/5, win) | 10.31 ms | **0.73** (5/5, win) | 28.06 ms | **0.27** (5/5, win) | 544,932 agree (PCRE2 count differs) |
| u/word/ru | 4.00 ms | 524 MB/s | 6.65 ms | **0.60** (5/5, win) | 4.04 ms | **0.99** (4/5, tie) | 11.29 ms | **0.35** (5/5, win) | 247,271 agree (PCRE2 count differs) |
| u/word/zh | 2.90 ms | 722 MB/s | 4.58 ms | **0.63** (5/5, win) | 3.16 ms | **0.92** (5/5, win) | 9.41 ms | **0.31** (5/5, win) | 195,485 agree (PCRE2 count differs) |
| u/word/bounded | 15.99 ms | 262 MB/s | 107.63 ms | **0.15** (5/5, win) | 14.90 ms | **1.08** (0/5, loss) | 34.88 ms | **0.46** (5/5, win) | 544,932 agree (PCRE2 count differs) |
| u/letter/uni | 7.95 ms | 527 MB/s | 14.43 ms | **0.55** (5/5, win) | 10.63 ms | **0.76** (5/5, win) | 28.97 ms | **0.27** (5/5, win) | 553,161 agree |
| u/letter/greek | 3.97 ms | 1,056 MB/s | 5.45 ms | **0.72** (5/5, win) | 6.92 ms | **0.57** (5/5, win) | 33.78 ms | **0.12** (5/5, win) | 62,287 agree |
| u/letter/cyrillic | 5.32 ms | 789 MB/s | 6.80 ms | **0.79** (5/5, win) | 7.16 ms | **0.75** (5/5, win) | 32.87 ms | **0.17** (5/5, win) | 121,602 agree |
| u/letter/han | 4.63 ms | 905 MB/s | 5.16 ms | **0.90** (5/5, win) | 7.27 ms | **0.64** (5/5, win) | 35.72 ms | **0.13** (5/5, win) | 30,647 agree (PCRE2 count differs) |
| u/letter/upper | 6.05 ms | 694 MB/s | 6.54 ms | **0.92** (5/5, win) | 7.08 ms | **0.85** (5/5, win) | 32.07 ms | **0.19** (5/5, win) | 61,501 agree |
| u/digit/uni | 4.88 ms | 860 MB/s | 5.19 ms | **0.94** (5/5, win) | 6.83 ms | **0.71** (5/5, win) | 34.29 ms | **0.14** (5/5, win) | 11,982 agree |
| u/space/uni | 7.54 ms | 556 MB/s | 12.80 ms | **0.59** (5/5, win) | 12.16 ms | **0.62** (5/5, win) | 47.19 ms | **0.16** (5/5, win) | 542,909 agree |
| u/nonspace/uni | 7.37 ms | 569 MB/s | 13.87 ms | **0.53** (5/5, win) | 10.82 ms | **0.68** (5/5, win) | 25.89 ms | **0.29** (5/5, win) | 542,910 agree |
| u/dot/uni | 16.99 ms | 247 MB/s | 22.79 ms | **0.75** (5/5, win) | 19.80 ms | **0.87** (5/5, win) | 65.06 ms | **0.26** (5/5, win) | 2,620,360 agree |
| u/extract/email | 72.0 us | 58,254 MB/s | 75.4 us | **0.95** (5/5, win) | 5.91 ms | **0.01** (5/5, win) | 59.62 ms | **0.00** (5/5, win) | 793 agree |
| u/extract/date | 65.5 us | 64,035 MB/s | 68.4 us | **0.96** (5/5, tie) | 6.62 ms | **0.01** (5/5, win) | 34.05 ms | **0.00** (5/5, win) | 964 agree |
| u/extract/ident | 15.75 ms | 266 MB/s | 102.88 ms | **0.15** (5/5, win) | 15.00 ms | **1.06** (1/5, loss) | 38.19 ms | **0.42** (5/5, win) | 495,807 agree (PCRE2 count differs) |
| u/extract/suffix | 5.32 ms | 394 MB/s | 41.38 ms | **0.13** (5/5, win) | 3.37 ms | **1.59** (0/5, loss) | 36.70 ms | **0.15** (5/5, win) | 0 agree |
| u/extract/cap-name | 10.48 ms | 400 MB/s | 61.34 ms | **0.17** (5/5, win) | 13.88 ms | **0.76** (5/5, win) | 41.26 ms | **0.25** (5/5, win) | 61,501 agree |
| u/sparse/emoji | 155.1 us | 27,038 MB/s | 3.50 ms | **0.04** (5/5, win) | 6.35 ms | **0.02** (5/5, win) | 33.59 ms | **0.00** (5/5, win) | 5,202 agree |
| u/none/words | 4.93 ms | 851 MB/s | 5.22 ms | **0.94** (4/5, win) | 14.42 ms | **0.34** (5/5, win) | 46.15 ms | **0.11** (5/5, win) | 33 agree |
| u/none/greek | 687.8 us | 3,049 MB/s | 725.5 us | **0.95** (5/5, win) | 3.32 ms | **0.21** (5/5, win) | 15.95 ms | **0.04** (5/5, win) | 0 agree |
| u/spans/word | 10.63 ms | 395 MB/s | 20.97 ms | **0.50** (5/5, win) | 11.10 ms | **0.96** (5/5, tie) | 29.40 ms | **0.36** (5/5, win) | 544,932 agree (PCRE2 count differs) |
| u/spans/ru | 5.31 ms | 395 MB/s | 9.66 ms | **0.55** (5/5, win) | 4.47 ms | **1.19** (0/5, loss) | 11.96 ms | **0.44** (5/5, win) | 247,271 agree (PCRE2 count differs) |
| u/spans/ci | 190.9 us | 21,974 MB/s | 416.6 us | **0.46** (5/5, win) | 1.89 ms | **0.10** (5/5, win) | 2.72 ms | **0.07** (5/5, win) | 1,749 agree |
| u/captures/pair | 51.73 ms | 81 MB/s | 55.51 ms | **0.93** (5/5, win) | 9.97 ms | **5.17** (0/5, loss) | 32.40 ms | **1.60** (0/5, loss) | 252,311 agree (PCRE2 count differs) |
| u/captures/name | 5.64 ms | 743 MB/s | 5.98 ms | **0.94** (4/5, win) | 7.69 ms | **0.73** (5/5, win) | 47.29 ms | **0.12** (5/5, win) | 3,515 agree |
| u/captures/date | 95.4 us | 43,958 MB/s | 105.8 us | **0.90** (5/5, win) | 7.20 ms | **0.01** (5/5, win) | 46.04 ms | **0.00** (5/5, win) | 964 agree |
| u/redos/nested-30 | 6 ns | 5,000 MB/s | 16 ns | **0.38** (5/5, win) | 7 ns | **0.86** (5/5, win) | 13 ns | **0.46** (5/5, win) | 0 agree |
| u/redos/nested-1000 | 13 ns | 76,923 MB/s | 245 ns | **0.05** (5/5, win) | 22 ns | **0.59** (5/5, win) | 28 ns | **0.46** (5/5, win) | 0 agree |
| u/redos/alt-30 | 6 ns | 5,000 MB/s | 16 ns | **0.35** (5/5, win) | 8 ns | **0.67** (5/5, win) | 13 ns | **0.46** (5/5, win) | 0 agree |
| u/compile/word | 46.7 us |  | 103.3 us | **0.45** (5/5, win) | 1.0 us | **46.23** (0/5, loss) | 83 ns | **562.25** (0/5, loss) | 1 agree |
| u/compile/letter | 41.4 us |  | 89.5 us | **0.46** (5/5, win) | 1.0 us | **39.79** (0/5, loss) | 83 ns | **503.01** (0/5, loss) | 1 agree |
| u/compile/ci | 4.2 us |  | 51.4 us | **0.08** (5/5, win) | 2.6 us | **1.61** (0/5, loss) | 250 ns | **16.66** (0/5, loss) | 1 agree |
| u/compile/scripts | 7.0 us |  | 24.5 us | **0.29** (5/5, win) | 2.7 us | **2.64** (0/5, loss) | 1.5 us | **4.67** (0/5, loss) | 1 agree |
| u/compile/ident | 83.8 us |  | 254.3 us | **0.33** (5/5, win) | 3.1 us | **27.09** (0/5, loss) | 1.2 us | **69.40** (0/5, loss) | 1 agree |

## WebAssembly

The count and is_match rows of both suites on both wasm builds (Node 24, V8). "direct /
LLVM" is the paired ratio of the two.

| row | clever wasm --direct | clever wasm (LLVM) | direct / LLVM | native C |
|---|---:|---:|---|---:|
| literal/common | 1.14 ms | 201.4 us | **5.67** (0/5) | 143.4 us |
| literal/word | 827.2 us | 49.1 us | **16.84** (0/5) | 35.0 us |
| literal/rare | 812.2 us | 36.4 us | **22.32** (0/5) | 26.2 us |
| literal/phrase | 824.7 us | 40.2 us | **20.79** (0/5) | 28.0 us |
| literal/none | 786.1 us | 34.3 us | **22.90** (0/5) | 26.0 us |
| literal/ci | 1.03 ms | 55.5 us | **18.62** (0/5) | 45.5 us |
| literal/code | 2.18 ms | 106.6 us | **20.48** (0/5) | 79.6 us |
| alt/3 | 19.51 ms | 11.31 ms | **1.73** (0/5) | 153.5 us |
| alt/10 | 26.20 ms | 15.22 ms | **1.72** (0/5) | 207.9 us |
| alt/keywords | 75.37 ms | 45.73 ms | **1.65** (0/5) | 2.07 ms |
| alt/ci | 52.45 ms | 30.64 ms | **1.71** (0/5) | 523.8 us |
| extract/email | 2.77 ms | 1.42 ms | **1.96** (0/5) | 936.0 us |
| extract/url | 3.22 ms | 947.9 us | **3.37** (0/5) | 768.2 us |
| extract/ipv4 | 19.23 ms | 5.20 ms | **3.69** (0/5) | 3.45 ms |
| extract/date | 2.55 ms | 829.8 us | **3.08** (0/5) | 562.2 us |
| extract/timestamp | 2.72 ms | 1.03 ms | **2.65** (0/5) | 683.5 us |
| extract/hex | 2.94 ms | 480.4 us | **6.17** (0/5) | 363.5 us |
| extract/ident | 12.51 ms | 9.97 ms | **1.25** (0/5) | 8.09 ms |
| extract/json-key | 4.22 ms | 3.17 ms | **1.33** (0/5) | 1.74 ms |
| extract/number | 10.48 ms | 5.75 ms | **1.84** (0/5) | 3.70 ms |
| dense/word | 3.85 ms | 3.12 ms | **1.23** (0/5) | 2.74 ms |
| dense/lower | 3.68 ms | 2.98 ms | **1.23** (0/5) | 2.52 ms |
| dense/space | 3.08 ms | 2.22 ms | **1.39** (0/5) | 1.91 ms |
| sparse/year | 1.53 ms | 403.3 us | **3.79** (0/5) | 435.9 us |
| sparse/ing | 3.12 ms | 3.08 ms | **1.01** (0/5) | 1.74 ms |
| sparse/heading | 429.5 us | 59.0 us | **7.31** (0/5) | 34.7 us |
| none/digits | 1.52 ms | 390.5 us | **3.86** (0/5) | 420.5 us |
| none/random | 7.46 ms | 4.80 ms | **1.55** (0/5) | 3.64 ms |
| none/ismatch | 7.12 ms | 4.71 ms | **1.52** (0/5) | 3.71 ms |
| redos/nested-20 | 49 ns | 36 ns | **1.36** (0/5) | 9 ns |
| redos/nested-25 | 49 ns | 35 ns | **1.40** (0/5) | 9 ns |
| redos/nested-30 | 48 ns | 35 ns | **1.37** (0/5) | 9 ns |
| redos/nested-100 | 72 ns | 36 ns | **2.00** (0/5) | 10 ns |
| redos/nested-1000 | 275 ns | 43 ns | **6.42** (0/5) | 17 ns |
| redos/nested-10000 | 2.3 us | 122 ns | **18.80** (0/5) | 91 ns |
| redos/alt-20 | 48 ns | 35 ns | **1.37** (0/5) | 9 ns |
| redos/alt-30 | 48 ns | 35 ns | **1.37** (0/5) | 9 ns |
| redos/alt-100 | 72 ns | 35 ns | **2.00** (0/5) | 10 ns |
| redos/alt-10000 | 2.3 us | 122 ns | **18.76** (0/5) | 89 ns |
| redos/optional-20 | 40 ns | 37 ns | **1.08** (0/5) | 11 ns |
| redos/optional-25 | 42 ns | 39 ns | **1.08** (0/5) | 12 ns |
| redos/optional-30 | 44 ns | 40 ns | **1.10** (0/5) | 13 ns |
| redos/optional-100 | 76 ns | 66 ns | **1.16** (0/5) | 30 ns |
| u/literal/ru | 1.05 ms | 46.3 us | **22.58** (0/5) | 35.2 us |
| u/literal/zh | 1.20 ms | 117.7 us | **10.23** (0/5) | 76.5 us |
| u/literal/el | 2.17 ms | 109.9 us | **19.69** (0/5) | 83.7 us |
| u/literal/en | 2.10 ms | 92.1 us | **22.80** (0/5) | 70.0 us |
| u/literal/none | 2.19 ms | 92.2 us | **23.75** (0/5) | 69.6 us |
| u/ci/en | 2.86 ms | 194.8 us | **14.73** (0/5) | 167.0 us |
| u/ci/ru | 17.47 ms | 10.20 ms | **1.71** (0/5) | 201.3 us |
| u/ci/el | 34.80 ms | 20.36 ms | **1.71** (0/5) | 336.5 us |
| u/ci/alt | 52.25 ms | 30.37 ms | **1.71** (0/5) | 472.6 us |
| u/ci/alt-ru | 18.93 ms | 11.40 ms | **1.66** (0/5) | 774.4 us |
| u/alt/ru | 17.45 ms | 10.42 ms | **1.67** (0/5) | 286.9 us |
| u/alt/mixed | 34.97 ms | 20.56 ms | **1.69** (0/5) | 413.4 us |
| u/word/uni | 15.68 ms | 11.02 ms | **1.42** (0/5) | 7.57 ms |
| u/word/ru | 8.34 ms | 5.32 ms | **1.57** (0/5) | 4.00 ms |
| u/word/zh | 6.20 ms | 4.22 ms | **1.46** (0/5) | 2.90 ms |
| u/word/bounded | 25.68 ms | 18.61 ms | **1.37** (0/5) | 15.99 ms |
| u/letter/uni | 16.20 ms | 11.46 ms | **1.40** (0/5) | 7.95 ms |
| u/letter/greek | 6.05 ms | 5.96 ms | **1.01** (1/5) | 3.97 ms |
| u/letter/cyrillic | 8.60 ms | 8.48 ms | **1.01** (0/5) | 5.32 ms |
| u/letter/han | 7.48 ms | 7.32 ms | **1.00** (2/5) | 4.63 ms |
| u/letter/upper | 9.90 ms | 9.51 ms | **1.03** (0/5) | 6.05 ms |
| u/digit/uni | 7.99 ms | 7.63 ms | **1.03** (1/5) | 4.88 ms |
| u/space/uni | 12.11 ms | 10.18 ms | **1.19** (0/5) | 7.54 ms |
| u/nonspace/uni | 15.61 ms | 10.90 ms | **1.43** (0/5) | 7.37 ms |
| u/dot/uni | 33.26 ms | 27.06 ms | **1.23** (0/5) | 16.99 ms |
| u/extract/email | 1.05 ms | 83.4 us | **12.62** (0/5) | 72.0 us |
| u/extract/date | 1.08 ms | 75.2 us | **14.37** (0/5) | 65.5 us |
| u/extract/ident | 24.63 ms | 18.18 ms | **1.36** (0/5) | 15.75 ms |
| u/extract/suffix | 8.28 ms | 5.55 ms | **1.50** (0/5) | 5.32 ms |
| u/extract/cap-name | 15.76 ms | 11.73 ms | **1.34** (0/5) | 10.48 ms |
| u/sparse/emoji | 2.35 ms | 219.5 us | **10.81** (0/5) | 155.1 us |
| u/none/words | 8.26 ms | 8.19 ms | **1.01** (1/5) | 4.93 ms |
| u/none/greek | 1.26 ms | 906.8 us | **1.39** (0/5) | 687.8 us |
| u/redos/nested-30 | 43 ns | 28 ns | **1.54** (0/5) | 6 ns |
| u/redos/nested-1000 | 270 ns | 37 ns | **7.30** (0/5) | 13 ns |
| u/redos/alt-30 | 42 ns | 28 ns | **1.50** (0/5) | 6 ns |

## Where clever-regex does not win, and why

- **`alt/10`** (`proof|kernel|…|memory` on prose, a tie at 0.96; 0.92 in round 2) and
  **`spans/alt`** (`Clever|Rust|Lean`, every span; 0.96, 0.95 in round 2): Teddy's scan over
  the prose between matches. Since round 3 the count export, into which clang inlines the
  scan, holds more strategies, and clang now reloads all eight Teddy tables from the stack
  on every 16-byte block (four in round 2). Two restructurings did not recover it ("Tried
  and rejected").
- **`u/extract/date`** (0.96; `u/extract/email` 0.95): a memchr scan for `-` or `@` is
  nearly all the work of both engines (58–64 GB/s); the candidates are few.
- **PCRE2's JIT on short structured matches** (URLs, timestamps, JSON keys, numbers, two
  captures rows, `spans/heading`): a JIT-compiled backtracker that succeeds where it starts
  does less per match than a lazy DFA's forward scan (and a reverse one, or a captures
  engine, after it). On `u/ci/ru` (`(?i)шерлок`, 2.19) and `u/extract/suffix` (`\w+ость\b`,
  no match, 1.59) PCRE2's JIT is faster too: there clever-regex runs Teddy over the 16
  case-variant prefixes of the literal, and a reverse-inner search from each `ость`; what
  PCRE2 does instead was not measured.
- **The shortest ReDoS haystacks against PCRE2** (7–8 ns against 9–10 ns): a JIT-compiled
  first-byte check.
- **WebAssembly**: the lowering of vector table lookups and the scalarized vectors of the
  direct emitter (above) are the Clever compiler's, not the engine's.

## Tried and rejected

- **Switching an ineffective prefilter off** (by average skip): IPv4 extraction 1.07 → 1.63
  in round 1; pausing it for 8 KiB instead was as bad. The DFA uses its prefilter at every
  start state; round 2 made the IPv4 candidates fewer instead.
- **A 4-byte Teddy fingerprint for 8 literals or fewer**: 3 bytes took alt/3 from 1.13 to
  0.93 (then 0.85 with the tables loaded once per search).
- **Re-arming the prefilter at every match restart while keeping the switch-off**: IPv4
  1.24.
- **Teddy's candidate lanes as a bit mask (`laneMask`, `ctz`)** instead of a loop over 16
  lanes (round 2): fewer instructions on `alt/keywords`, but clang then spilled the tables
  of the scan loop and `alt/10` was 6–13% slower; also with the scan and the verification in
  separate loops. The lane loop stays.
- **The reverse inner prefix's DFA loop with the hot loop's unchecked table load**: no
  change on `spans/email` (the cost is the search's setup); the class-run prefix replaced
  that DFA for the common case instead.
- **A law for `findLastByte`'s lane (`63 - clz(m)`)**: its bit-blasting passed 6 GB; not
  added.
- **Round 3, Unicode:**
  - Literal sets of up to 64 case variants, trimmed to 7 bytes: `(?i)Шерлок|Холмс|Ватсон|
    Мориарти` 2.35 → 11.0 ms (Teddy's 8 buckets overloaded); bucketing by first byte, at 21
    prefixes, took it to 0.75 ms instead.
  - A prefilter on case-variant prefixes for that row: 2.85 ms, `u/ci/ru` slower.
  - A 32-byte Teddy step: `alt/10` 26% slower.
  - The required byte checked at every search of a count: the reverse-inner rows slower; it
    is checked once per count, and not with reverse inner or a start anchor.
  - Unicode class runs for classes sparse in text (`\p{Greek}`, `\p{Han}`, `\d`): the lazy
    DFA skips non-members faster (4.0 against 5.3 ms); for long minimums (`\w{40}`), the
    same.
  - The leading-byte prefilter for every three- and four-byte lead: `\p{Han}+` on Chinese
    text 55% slower even with the prefilter paused; it keeps to E2 and F0–F4.
  - For `alt/10`'s register pressure: a Teddy loop with constant offsets for ASCII sets (no
    change), and an inner block loop without calls (242–266 µs against 220 µs).
