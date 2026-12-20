# Benchmarks

clever-regex against Rust `regex` 1.13.2 and PCRE2 10.49 (its JIT and its interpreter), in
process, on one machine, in two suites: the bytes suite (`regex::bytes` with Unicode off,
55 rows, as in rounds 1 and 2) and the Unicode suite (`regex::Regex`, Unicode on, on UTF-8
text; 47 rows, new in round 3); and clever-regex's two WebAssembly builds in Node. The
numbers are round 3: the code of commit `85a9fe6` (`src/` tree `2a1aa79`), raw log
`bench/results/round3-2026-11-23.txt`. Round 2 (raw log
`bench/results/round2-2026-11-23.txt`) is compared row by row below. `bench/run.sh`
reproduces a run; `bench/report.py LOG [--vs EARLIER-LOG]` makes these tables from it.

**Summary.**

- **Bytes suite, against Rust regex: 52 wins, 3 ties, 0 losses** over 55 rows (round 2: 54
  wins, 1 tie; ratio = clever-regex's time / Rust's, the median of 5 paired rounds; within
  5% of 1 is a tie).
  - Literals 0.72–0.88, case-insensitive 0.32; literal sets 0.50–0.89 and the tie `alt/10`;
    structured extraction 9 of 9 rows, 0.57–0.90; dense matches 0.33–0.42; sparse 0.57–0.94;
    no match 0.60–0.73; every span of `find_iter` 0.45–0.79 and the tie `spans/alt`;
    captures 0.57–0.73 and the tie `captures/email`; ReDoS 0.04–0.91; compilation 0.12–0.47.
  - The ties: `alt/10` (0.96, faster in 5 of 5 rounds; a win at 0.92 in round 2) and
    `spans/alt` (0.99, 4 of 5; a tie at 0.95 in round 2), both Teddy scans of prose, and
    `captures/email` (0.96, 5 of 5; 0.85 in round 2): below, "Where clever-regex does not
    win".
- **Unicode suite, against Rust regex: 46 wins, 1 tie, 0 losses** over 47 rows.
  - Literals in Russian, Chinese, Greek and English 0.85–0.93; Unicode case-insensitive
    literals and sets 0.42–0.94 (`(?i)Шерлок|Холмс|Ватсон|Мориарти` 0.62); literal sets
    0.63–0.86.
  - Runs of a Unicode class (`\w+`, `\p{L}+`, `\s+`, `\S+`, `.`) 0.54–0.77, scripts and
    `\d+` 0.74–0.94; every span of `\w+` 0.50–0.55.
  - Unicode word boundaries 0.13–0.17: Rust's lazy DFA quits at the first non-ASCII byte
    when a pattern has a Unicode `\b`, and a slower engine finishes (`\b\w+\b`: 107 ms
    against 16 ms); clever-regex's lazy DFA answers Unicode `\b` itself.
  - `\p{Emoji_Presentation}` 0.05 (a search for its leading bytes); captures 0.89–0.94;
    ReDoS shapes with `\w` 0.05–0.38; compilation of Unicode classes 0.07–0.46.
  - The tie: `u/extract/date` (0.95, faster in 5 of 5 rounds), like `u/extract/email`
    (0.94): one memchr scan of `-` or `@` at 59–65 GB/s is nearly all the work of both
    engines.
- **What round 3 changed** (docs/DESIGN.md has the details): Unicode mode (generated tables,
  UTF-8 automata, the lazy DFA's Unicode word boundaries); Unicode class runs answered per
  character from a BMP bitmap; UTF-8-aware prefilters (rare bytes past ASCII from memchr's
  ranking, multi-byte literals spliced, Teddy fingerprints on continuation bytes and buckets
  by first byte, case variants staged for Teddy, a case-insensitive string after a short
  lead, the leading bytes of symbol and emoji classes); a required byte checked once per
  search; byte-class refinement in O(range) and the forward UTF-8 trie reused for the
  reverse NFA (Unicode `\w+` compiles in 47 µs, Rust's in 104 µs); a literal counted with
  one setup (the literal rows 4–6% faster than round 2's code); each strategy called
  directly when no match can be empty, and `findAt` an inline dispatch (per-call cost); no
  scratch fills a small pattern's compile does not need.
- **Against round 2, on the bytes rows.** Round 2's code and round 3's, built the same way
  and run alternately on the same host, clever-regex only, in three A/B runs (2, 5 and 3
  rounds; per-row noise about ±5%, more under the host's load): round 3 is 5–22% faster on
  the literal rows (a literal counted with one setup) and 3–22% slower on 15 to 30 rows
  depending on the run, among them compilation (4–15%), the Teddy sets (`alt/keywords`,
  `alt/10`, `spans/alt`, `alt/ci`), the shortest ReDoS haystacks (+1 ns), and the spans and
  captures rows (5–12%). Round 3's strategies sit on the same search and compile paths and
  each adds tests or scratch; making `findAt` an inline dispatch and skipping a small
  pattern's unneeded compile fills recovered part of it. **Open:** in the two later A/B runs
  six count rows led by a prefilter (`extract/ipv4`, `extract/number`, `extract/hex`,
  `extract/json-key`, `extract/url`, `sparse/heading`) were 1.3–3.2× slower in round 3's
  build in every round, while the same binary run alone, with or without ASLR, and every
  logged run of the full benchmark (which interleaves PCRE2) took the normal time
  (`extract/ipv4` 3.5 ms in both rounds' code). It depends on how the process runs, not on
  the input, and is not explained yet. Against Rust each row keeps its round 2 verdict
  except `alt/10` and `captures/email`, wins then and ties (0.96) now.
- **ReDoS.** Every engine of clever-regex is linear: on `^(a?){n}a{n}$` PCRE2's JIT takes
  1.9 ms at n = 20 and stops at its match limit from n = 25 (4.5 ms, no answer), its
  interpreter 24 ms and 118 ms; clever-regex takes 12 to 32 ns, Rust 16 to 35 ns. On
  `(a+)+b` and `(a|aa)+b` over 10,000 bytes clever-regex answers in 91 ns (the required `b`
  is looked for first), Rust regex in 2.4 µs, PCRE2 in 161–171 ns.
- **Against PCRE2's JIT,** a backtracker compiled to machine code: clever-regex wins most
  rows of both suites (literals, literal sets, case-insensitive search, dense matches, runs,
  Unicode classes, everything that backtracks). PCRE2's JIT is faster on six bytes
  extraction and captures rows (1.21–1.70), random bytes without a match (1.15–1.16), the
  shortest ReDoS haystacks (7–8 ns against 9–10 ns), `u/ci/ru` (2.19) and
  `u/extract/suffix` (1.60), and on three Unicode rows where it counts other matches
  (below). It compiles faster but for literals, Unicode classes 1.4–47× (564× without the
  JIT): it builds no automaton, and tests a class's property at match time.
- **WebAssembly.** The LLVM route runs the rows bound by an automaton or the run tables at
  0.9–1.7× native time in both suites and the literal rows at 1.2–1.7×, but the Teddy rows
  15–73× slower: Clever lowers `lookup16` (NEON `TBL`, which Teddy uses) to a loop over the
  lanes on the wasm C route, not to `i8x16.swizzle`. The direct emitter scalarizes every
  vector operation: the literal rows are 6–24× slower than through LLVM, the rows bound by a
  DFA or the run tables 1.0–1.6× (up to 3.8× where a vector prefilter leads).

## Round 4: bounded word runs and PCRE mode

Raw logs: `bench/results/round4-2026-12-11.txt` (commit `a952847`, 3 rounds, all three
suites) and `bench/results/round4-base-2026-12-11.txt` (the same harness on the commit
before, `6d1b31c`, bytes and Unicode suites). The host was shared with other work (load 4–11
during both runs), so differences under about 5% are noise here; the round 3 tables
(below) are not redone.

**Against Rust regex: bytes suite 55 wins, 2 ties, 0 losses (57 rows); Unicode suite 44
wins, 4 ties, 0 losses (48 rows).** No row loses. Four rows went from a narrow win to a
tie (`captures/email` 0.92 → 0.95, `u/extract/date` 0.94 → 0.95, `u/captures/pair` 0.94 →
0.98, `u/captures/name` 0.93 → 1.01); clever-regex's own time on them moved by −2% to +4%.
Run interleaved, base and new binary alternating on the same load, they and `alt/10` /
`spans/alt` came out at 0.97–1.07 of the base time in a first run of 5 rounds and 1.03–1.05
in a second of 6, inside a round-to-round spread of ±20% on this host. Counted in
instructions retired instead (load-independent; per search, fixed costs subtracted), the
new code does 0.17% more on `alt/10` (count) and 0.9% more on `captures/email` (captures,
about 37 instructions per `captures_at` call: the PCRE dispatch and its error check).

**Bounded word runs** (`\b`, a class within the word bytes `{m,}` or `{m,n}`, `\b`; new rows):

| row | pattern | before | now | Rust regex | PCRE2 JIT |
|---|---|---:|---:|---:|---:|
| extract/caps | `\b[A-Z]{4,}\b` on code | 4.68 ms | 735 us (0.15 of Rust) | 5.23 ms | 2.08 ms |
| extract/caps-range | `\b[A-Z]{2,8}\b` on prose | 1.75 ms | 206 us (0.10) | 1.96 ms | 657 us |
| u/extract/caps | `\b[A-Z]{4,}\b`, flags 96, on uni | 9.24 ms | 293 us (0.004) | 69.54 ms | 1.34 ms |

On the 45.6 MB `big.txt` of clever-rg's benchmarks, in process: `\b[A-Z]{4,}\b` 55–57 ms →
6.5 ms (flags 2, 34 and 98: same matches and checksums before and after), PCRE2's JIT
20.4 ms.

**PCRE mode** (flag 128; `bench/rows-pcre.tsv`, bytes mode; PCRE2 with its default
optimizations; Rust regex has no such rows):

| row | pattern | clever-regex | PCRE2 JIT | ratio | PCRE2 | ratio |
|---|---|---:|---:|---|---:|---|
| p/ahead/call | `\w+(?=\()` | 978 us | 11.47 ms | **0.09** | 166.38 ms | **0.01** |
| p/ahead/none | `\w+(?=\(mut )` | 86 us | 11.61 ms | **0.01** | 173.75 ms | **0.00** |
| p/ahead/ms | `\d+(?=ms)` | 1.58 ms | 4.95 ms | **0.33** | 55.24 ms | **0.03** |
| p/behind/fun | `(?<=fun )\w+` | 338 us | 10.95 ms | **0.03** | 64.01 ms | **0.01** |
| p/behind/both | `(?<=fun )\w+(?=\()` | 180 us | 11.50 ms | **0.02** | 64.84 ms | **0.00** |
| p/behind/neg | `(?<!\d)\d{3}(?!\d)` | 15.72 ms | 4.92 ms | **3.00** | 34.61 ms | **0.46** |
| p/backref/eq | `(\w+) == \1` | 552 us | 16.30 ms | **0.03** | 71.03 ms | **0.01** |
| p/backref/double | `\b(\w+)\s+\1\b` | 25.01 ms | 6.26 ms | **3.87** | 23.27 ms | **1.06** |
| p/backref/quote | `(["'])[^"']*\1` | 8.01 ms | 988 us | **7.46** | 3.53 ms | **2.47** |
| p/atomic/assign | `(?>\w+)\s*:=` | 1.87 ms | 17.20 ms | **0.12** | 79.10 ms | **0.02** |
| p/possessive/ident | `[A-Za-z_]\w*+\(` | 1.04 ms | 12.78 ms | **0.09** | 50.02 ms | **0.02** |
| p/keep/value | `duration=\K\d+` (spans) | 1.91 ms | 468 us | **4.12** | 2.47 ms | **0.72** |

Every row's count agrees with PCRE2's. Where the regular over-approximation of the pattern
is rare in the text (a literal in a look-around, ` == `, `fun `), its prefilter and lazy
DFA skip nearly everything and the backtracker runs a few thousand times: 10–100× faster
than PCRE2's JIT. Where it matches nearly everywhere (`\b(\w+)\s+\w+\b`, every pair of
words; `\d{3}` in logs; any quoted string), the search pays a forward and a reverse lazy-DFA
pass and a backtracking attempt per candidate, and PCRE2's JIT, which runs the pattern
directly, is 3–7× faster (below, "Where clever-regex does not win").

On `big.txt` (45.6 MB, flags 162 = Unicode, multi-line and PCRE, the way clever-rg `-P`
compiles): `\w+(?=\(mut )` 0.9 ms (0 matches; PCRE2 JIT 83 ms, 180 ms with UCP) and
`(\w+) == \1` 3.6 ms (536 matches, the same checksum as PCRE2's; JIT 376 ms, 1,352 ms with
UCP); ripgrep with PCRE2's JIT takes 139 ms and 220 ms on them as whole processes
(clever-rg's RESULTS.md).

## Round 2 → round 3

clever-regex's time and its ratio to Rust regex in each round, on the bytes rows
(`bench/report.py bench/results/round3-2026-11-23.txt --vs
bench/results/round2-2026-11-23.txt`). The two runs were hours apart, at other loads: see
"Against round 2" above for the same-host comparison of the code.

| row | clever-regex before | now | ratio to Rust before | now |
|---|---:|---:|---|---|
| literal/common | 136.8 us | 117.9 us | **0.90** (win) | **0.72** (win) |
| literal/word | 35.9 us | 36.0 us | **0.88** (win) | **0.83** (win) |
| literal/rare | 27.4 us | 27.5 us | **0.91** (win) | **0.86** (win) |
| literal/phrase | 31.3 us | 29.7 us | **0.90** (win) | **0.85** (win) |
| literal/none | 27.5 us | 26.1 us | **0.94** (win) | **0.88** (win) |
| literal/ci | 47.2 us | 47.8 us | **0.32** (win) | **0.32** (win) |
| literal/code | 84.4 us | 80.2 us | **0.92** (win) | **0.86** (win) |
| alt/3 | 148.5 us | 154.6 us | **0.87** (win) | **0.89** (win) |
| alt/10 | 197.8 us | 212.3 us | **0.92** (win) | **0.96** (tie) |
| alt/keywords | 1.95 ms | 2.12 ms | **0.49** (win) | **0.50** (win) |
| alt/ci | 505.5 us | 523.5 us | **0.67** (win) | **0.66** (win) |
| extract/email | 877.2 us | 896.3 us | **0.68** (win) | **0.71** (win) |
| extract/url | 681.5 us | 689.6 us | **0.71** (win) | **0.71** (win) |
| extract/ipv4 | 3.42 ms | 3.51 ms | **0.74** (win) | **0.76** (win) |
| extract/date | 560.0 us | 573.7 us | **0.71** (win) | **0.70** (win) |
| extract/timestamp | 670.8 us | 683.8 us | **0.84** (win) | **0.87** (win) |
| extract/hex | 356.9 us | 358.5 us | **0.79** (win) | **0.76** (win) |
| extract/ident | 7.79 ms | 8.30 ms | **0.54** (win) | **0.57** (win) |
| extract/json-key | 1.69 ms | 1.73 ms | **0.92** (win) | **0.90** (win) |
| extract/number | 4.06 ms | 4.01 ms | **0.71** (win) | **0.70** (win) |
| dense/word | 2.71 ms | 2.86 ms | **0.40** (win) | **0.39** (win) |
| dense/lower | 2.54 ms | 2.68 ms | **0.40** (win) | **0.42** (win) |
| dense/space | 1.83 ms | 1.99 ms | **0.33** (win) | **0.33** (win) |
| sparse/year | 374.2 us | 456.9 us | **0.53** (win) | **0.57** (win) |
| sparse/ing | 1.74 ms | 1.85 ms | **0.93** (win) | **0.94** (win) |
| sparse/heading | 36.1 us | 37.3 us | **0.90** (win) | **0.93** (win) |
| none/digits | 372.8 us | 451.6 us | **0.53** (win) | **0.60** (win) |
| none/random | 3.60 ms | 3.78 ms | **0.74** (win) | **0.73** (win) |
| none/ismatch | 3.66 ms | 3.74 ms | **0.75** (win) | **0.73** (win) |
| spans/word | 3.92 ms | 4.24 ms | **0.43** (win) | **0.45** (win) |
| spans/ident | 10.54 ms | 11.77 ms | **0.47** (win) | **0.51** (win) |
| spans/email | 934.9 us | 944.6 us | **0.74** (win) | **0.75** (win) |
| spans/date | 584.1 us | 639.0 us | **0.75** (win) | **0.79** (win) |
| spans/alt | 160.7 us | 173.2 us | **0.95** (tie) | **0.99** (tie) |
| spans/heading | 38.4 us | 42.5 us | **0.64** (win) | **0.66** (win) |
| captures/date | 1.04 ms | 1.11 ms | **0.71** (win) | **0.73** (win) |
| captures/kv | 4.90 ms | 5.28 ms | **0.53** (win) | **0.57** (win) |
| captures/email | 2.68 ms | 2.88 ms | **0.85** (win) | **0.96** (tie) |
| redos/nested-20 | 8 ns | 9 ns | **0.57** (win) | **0.56** (win) |
| redos/nested-25 | 8 ns | 9 ns | **0.57** (win) | **0.53** (win) |
| redos/nested-30 | 8 ns | 9 ns | **0.53** (win) | **0.50** (win) |
| redos/nested-100 | 10 ns | 11 ns | **0.32** (win) | **0.31** (win) |
| redos/nested-1000 | 16 ns | 17 ns | **0.07** (win) | **0.07** (win) |
| redos/nested-10000 | 91 ns | 91 ns | **0.04** (win) | **0.04** (win) |
| redos/alt-20 | 9 ns | 10 ns | **0.60** (win) | **0.59** (win) |
| redos/alt-30 | 9 ns | 10 ns | **0.60** (win) | **0.56** (win) |
| redos/alt-100 | 10 ns | 11 ns | **0.32** (win) | **0.31** (win) |
| redos/alt-10000 | 85 ns | 91 ns | **0.04** (win) | **0.04** (win) |
| redos/optional-20 | 11 ns | 12 ns | **0.92** (win) | **0.75** (win) |
| redos/optional-25 | 12 ns | 13 ns | **0.92** (win) | **0.76** (win) |
| redos/optional-30 | 13 ns | 14 ns | **0.88** (win) | **0.78** (win) |
| redos/optional-100 | 30 ns | 32 ns | **0.88** (win) | **0.91** (win) |
| compile/literal | 708 ns | 750 ns | **0.45** (win) | **0.47** (win) |
| compile/email | 3.0 us | 3.5 us | **0.42** (win) | **0.45** (win) |
| compile/keywords | 5.4 us | 5.9 us | **0.11** (win) | **0.12** (win) |

Verdicts before → now: tie → tie: 1, win → tie: 2, win → win: 52.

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
  (`tools/heavy.sh`) for its 10 minutes, started once the 1-minute load average was below 6
  (2.6), and stayed at 2.2–3.4. Paired ratios absorb most of the host's state, not all:
  runs of nearly the same code an hour or two earlier (`fa92f30`, `eb4e80b`) put the
  literal rows at 0.69–0.89, `spans/heading` at 0.66–0.76 and `captures/email` at
  0.92–0.93.
- **Corpora** (`bench/corpus.py`, SHA-256 in the log): `prose`, 1.5 MiB of the Markdown of
  cleverlang `2dc97bc7`; `code`, 4 MiB of its `.clvr` and `.lean` sources; `json`, 2 MiB of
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
| literal/common | 117.9 us | 13,343 MB/s | 164.5 us | **0.72** (5/5, win) | 259.2 us | **0.45** (5/5, win) | 2.42 ms | **0.05** (5/5, win) | 12,775 agree |
| literal/word | 36.0 us | 43,691 MB/s | 43.1 us | **0.83** (5/5, win) | 45.5 us | **0.79** (5/5, win) | 144.4 us | **0.25** (5/5, win) | 983 agree |
| literal/rare | 27.5 us | 57,283 MB/s | 32.0 us | **0.86** (5/5, win) | 28.8 us | **0.95** (5/5, tie) | 91.8 us | **0.30** (5/5, win) | 0 agree |
| literal/phrase | 29.7 us | 53,017 MB/s | 35.0 us | **0.85** (5/5, win) | 62.7 us | **0.47** (5/5, win) | 2.14 ms | **0.01** (5/5, win) | 12 agree |
| literal/none | 26.1 us | 60,205 MB/s | 29.7 us | **0.88** (5/5, win) | 28.6 us | **0.91** (5/5, win) | 63.6 us | **0.41** (5/5, win) | 0 agree |
| literal/ci | 47.8 us | 32,911 MB/s | 151.8 us | **0.32** (5/5, win) | 71.6 us | **0.67** (5/5, win) | 388.4 us | **0.12** (5/5, win) | 774 agree |
| literal/code | 80.2 us | 52,293 MB/s | 93.1 us | **0.86** (5/5, win) | 193.2 us | **0.42** (5/5, win) | 1.72 ms | **0.05** (5/5, win) | 58 agree |
| alt/3 | 154.6 us | 10,172 MB/s | 174.8 us | **0.89** (5/5, win) | 1.34 ms | **0.12** (5/5, win) | 816.8 us | **0.19** (5/5, win) | 2,022 agree |
| alt/10 | 212.3 us | 7,408 MB/s | 221.8 us | **0.96** (5/5, tie) | 2.92 ms | **0.07** (5/5, win) | 21.50 ms | **0.01** (5/5, win) | 3,372 agree |
| alt/keywords | 2.12 ms | 1,983 MB/s | 4.15 ms | **0.50** (5/5, win) | 10.38 ms | **0.20** (5/5, win) | 41.18 ms | **0.05** (5/5, win) | 35,645 agree |
| alt/ci | 523.5 us | 8,012 MB/s | 791.2 us | **0.66** (5/5, win) | 3.54 ms | **0.15** (5/5, win) | 13.51 ms | **0.04** (5/5, win) | 9,663 agree |
| extract/email | 896.3 us | 4,679 MB/s | 1.27 ms | **0.71** (5/5, win) | 3.24 ms | **0.28** (5/5, win) | 50.26 ms | **0.02** (5/5, win) | 17,439 agree |
| extract/url | 689.6 us | 6,082 MB/s | 971.2 us | **0.71** (5/5, win) | 558.4 us | **1.28** (0/5, loss) | 1.27 ms | **0.54** (5/5, win) | 17,439 agree |
| extract/ipv4 | 3.51 ms | 1,196 MB/s | 4.60 ms | **0.76** (5/5, win) | 4.64 ms | **0.76** (5/5, win) | 19.25 ms | **0.18** (5/5, win) | 17,439 agree |
| extract/date | 573.7 us | 7,311 MB/s | 814.0 us | **0.70** (5/5, win) | 593.8 us | **0.97** (3/5, tie) | 18.05 ms | **0.03** (5/5, win) | 17,439 agree |
| extract/timestamp | 683.8 us | 6,134 MB/s | 786.1 us | **0.87** (5/5, win) | 410.5 us | **1.67** (0/5, loss) | 15.42 ms | **0.04** (5/5, win) | 17,439 agree |
| extract/hex | 358.5 us | 11,698 MB/s | 468.6 us | **0.76** (5/5, win) | 363.3 us | **1.00** (3/5, tie) | 3.64 ms | **0.10** (5/5, win) | 17,439 agree |
| extract/ident | 8.30 ms | 506 MB/s | 14.35 ms | **0.57** (5/5, win) | 13.02 ms | **0.64** (5/5, win) | 28.85 ms | **0.29** (5/5, win) | 653,064 agree |
| extract/json-key | 1.73 ms | 1,213 MB/s | 1.91 ms | **0.90** (5/5, win) | 1.16 ms | **1.55** (0/5, loss) | 2.80 ms | **0.63** (5/5, win) | 32,638 agree |
| extract/number | 4.01 ms | 523 MB/s | 5.57 ms | **0.70** (5/5, win) | 3.28 ms | **1.21** (0/5, loss) | 9.51 ms | **0.42** (5/5, win) | 170,863 agree |
| dense/word | 2.86 ms | 551 MB/s | 6.88 ms | **0.39** (5/5, win) | 4.59 ms | **0.62** (5/5, win) | 9.01 ms | **0.32** (5/5, win) | 261,042 agree |
| dense/lower | 2.68 ms | 586 MB/s | 6.45 ms | **0.42** (5/5, win) | 3.76 ms | **0.71** (5/5, win) | 8.11 ms | **0.33** (5/5, win) | 225,480 agree |
| dense/space | 1.99 ms | 790 MB/s | 5.61 ms | **0.33** (5/5, win) | 3.47 ms | **0.57** (5/5, win) | 7.77 ms | **0.25** (5/5, win) | 250,097 agree |
| sparse/year | 456.9 us | 3,443 MB/s | 790.0 us | **0.57** (5/5, win) | 636.3 us | **0.73** (5/5, win) | 1.66 ms | **0.27** (5/5, win) | 1,571 agree |
| sparse/ing | 1.85 ms | 851 MB/s | 1.98 ms | **0.94** (5/5, win) | 2.62 ms | **0.70** (5/5, win) | 36.97 ms | **0.05** (5/5, win) | 3,088 agree |
| sparse/heading | 37.3 us | 42,178 MB/s | 40.5 us | **0.93** (3/5, win) | 44.4 us | **0.84** (5/5, win) | 1.35 ms | **0.03** (5/5, win) | 735 agree |
| none/digits | 451.6 us | 3,483 MB/s | 747.9 us | **0.60** (5/5, win) | 646.5 us | **0.70** (5/5, win) | 1.71 ms | **0.26** (5/5, win) | 10 agree |
| none/random | 3.78 ms | 1,111 MB/s | 5.15 ms | **0.73** (5/5, win) | 3.26 ms | **1.16** (0/5, loss) | 8.84 ms | **0.42** (5/5, win) | 0 agree |
| none/ismatch | 3.74 ms | 1,121 MB/s | 5.16 ms | **0.73** (5/5, win) | 3.26 ms | **1.15** (0/5, loss) | 8.71 ms | **0.42** (5/5, win) | 0 agree |
| spans/word | 4.24 ms | 371 MB/s | 9.44 ms | **0.45** (5/5, win) | 5.06 ms | **0.84** (5/5, win) | 9.87 ms | **0.43** (5/5, win) | 261,042 agree |
| spans/ident | 11.77 ms | 356 MB/s | 22.89 ms | **0.51** (5/5, win) | 14.06 ms | **0.84** (5/5, win) | 30.26 ms | **0.38** (5/5, win) | 653,064 agree |
| spans/email | 944.6 us | 4,440 MB/s | 1.25 ms | **0.75** (5/5, win) | 3.27 ms | **0.29** (5/5, win) | 49.84 ms | **0.02** (5/5, win) | 17,439 agree |
| spans/date | 639.0 us | 6,564 MB/s | 811.9 us | **0.79** (5/5, win) | 620.5 us | **1.03** (0/5, tie) | 17.73 ms | **0.04** (5/5, win) | 17,439 agree |
| spans/alt | 173.2 us | 9,081 MB/s | 175.5 us | **0.99** (4/5, tie) | 1.34 ms | **0.13** (5/5, win) | 816.0 us | **0.21** (5/5, win) | 2,022 agree |
| spans/heading | 42.5 us | 37,044 MB/s | 64.2 us | **0.66** (5/5, win) | 44.9 us | **0.95** (4/5, win) | 1.29 ms | **0.03** (5/5, win) | 735 agree |
| captures/date | 1.11 ms | 3,783 MB/s | 1.51 ms | **0.73** (5/5, win) | 655.3 us | **1.70** (0/5, loss) | 21.37 ms | **0.05** (5/5, win) | 17,439 agree |
| captures/kv | 5.28 ms | 794 MB/s | 9.32 ms | **0.57** (5/5, win) | 3.86 ms | **1.36** (0/5, loss) | 59.13 ms | **0.09** (5/5, win) | 52,317 agree |
| captures/email | 2.88 ms | 1,457 MB/s | 3.03 ms | **0.96** (5/5, tie) | 3.22 ms | **0.90** (5/5, win) | 65.34 ms | **0.04** (5/5, win) | 17,439 agree |
| redos/nested-20 | 9 ns | 2,222 MB/s | 17 ns | **0.56** (5/5, win) | 8 ns | **1.12** (0/5, loss) | 14 ns | **0.64** (5/5, win) | 0 agree |
| redos/nested-25 | 9 ns | 2,778 MB/s | 17 ns | **0.53** (5/5, win) | 8 ns | **1.12** (0/5, loss) | 14 ns | **0.64** (5/5, win) | 0 agree |
| redos/nested-30 | 9 ns | 3,333 MB/s | 18 ns | **0.50** (5/5, win) | 8 ns | **1.12** (0/5, loss) | 14 ns | **0.64** (5/5, win) | 0 agree |
| redos/nested-100 | 11 ns | 9,091 MB/s | 36 ns | **0.31** (5/5, win) | 9 ns | **1.22** (0/5, loss) | 15 ns | **0.73** (5/5, win) | 0 agree |
| redos/nested-1000 | 17 ns | 58,824 MB/s | 249 ns | **0.07** (5/5, win) | 22 ns | **0.77** (5/5, win) | 30 ns | **0.57** (5/5, win) | 0 agree |
| redos/nested-10000 | 91 ns | 109,890 MB/s | 2.4 us | **0.04** (5/5, win) | 172 ns | **0.53** (5/5, win) | 182 ns | **0.51** (5/5, win) | 0 agree |
| redos/alt-20 | 10 ns | 2,000 MB/s | 17 ns | **0.59** (5/5, win) | 8 ns | **1.25** (0/5, loss) | 14 ns | **0.71** (5/5, win) | 0 agree |
| redos/alt-30 | 10 ns | 3,000 MB/s | 18 ns | **0.56** (5/5, win) | 8 ns | **1.25** (0/5, loss) | 14 ns | **0.71** (5/5, win) | 0 agree |
| redos/alt-100 | 11 ns | 9,091 MB/s | 36 ns | **0.31** (5/5, win) | 9 ns | **1.22** (0/5, loss) | 15 ns | **0.73** (5/5, win) | 0 agree |
| redos/alt-10000 | 91 ns | 109,890 MB/s | 2.4 us | **0.04** (5/5, win) | 172 ns | **0.53** (5/5, win) | 182 ns | **0.50** (5/5, win) | 0 agree |
| redos/optional-20 | 12 ns | 1,667 MB/s | 16 ns | **0.75** (5/5, win) | 1.89 ms | **0.00** (5/5, win) | 24.37 ms | **0.00** (5/5, win) | 1 agree |
| redos/optional-25 | 13 ns | 1,923 MB/s | 17 ns | **0.76** (5/5, win) | 4.51 ms | match limit | 119.13 ms | match limit | 1 agree |
| redos/optional-30 | 14 ns | 2,143 MB/s | 18 ns | **0.78** (5/5, win) | 4.53 ms | match limit | 118.60 ms | match limit | 1 agree |
| redos/optional-100 | 32 ns | 3,125 MB/s | 35 ns | **0.91** (5/5, win) | 4.49 ms | match limit | 119.46 ms | match limit | 1 agree |
| compile/literal | 750 ns |  | 1.6 us | **0.47** (5/5, win) | 1.6 us | **0.47** (5/5, win) | 209 ns | **3.40** (0/5, loss) | 1 agree |
| compile/email | 3.5 us |  | 7.7 us | **0.45** (5/5, win) | 2.2 us | **1.59** (0/5, loss) | 416 ns | **8.31** (0/5, loss) | 1 agree |
| compile/keywords | 5.9 us |  | 48.6 us | **0.12** (5/5, win) | 4.3 us | **1.39** (0/5, loss) | 958 ns | **6.13** (0/5, loss) | 1 agree |

### Unicode suite (`regex::Regex`; clever-regex flags 96; PCRE2 `UTF | UCP`)

| row | clever-regex | throughput | Rust regex | ratio (rounds won) | PCRE2 JIT | ratio | PCRE2 | ratio | counts |
|---|---:|---:|---:|---|---:|---|---:|---|---|
| u/literal/ru | 35.2 us | 59,565 MB/s | 41.2 us | **0.86** (5/5, win) | 64.1 us | **0.55** (5/5, win) | 8.97 ms | **0.00** (5/5, win) | 24 agree |
| u/literal/zh | 89.2 us | 23,509 MB/s | 96.7 us | **0.93** (5/5, win) | 105.5 us | **0.85** (5/5, win) | 1.56 ms | **0.06** (5/5, win) | 4,800 agree |
| u/literal/el | 84.5 us | 49,661 MB/s | 99.5 us | **0.85** (5/5, win) | 99.3 us | **0.85** (5/5, win) | 2.24 ms | **0.04** (5/5, win) | 1,052 agree |
| u/literal/en | 70.0 us | 59,884 MB/s | 81.8 us | **0.86** (5/5, win) | 102.1 us | **0.68** (5/5, win) | 223.1 us | **0.31** (5/5, win) | 12 agree |
| u/literal/none | 69.6 us | 60,278 MB/s | 81.5 us | **0.85** (5/5, win) | 94.1 us | **0.74** (5/5, win) | 4.59 ms | **0.02** (5/5, win) | 0 agree |
| u/ci/en | 166.7 us | 25,166 MB/s | 397.3 us | **0.42** (5/5, win) | 1.88 ms | **0.09** (5/5, win) | 2.72 ms | **0.06** (5/5, win) | 1,749 agree |
| u/ci/ru | 202.0 us | 10,380 MB/s | 235.8 us | **0.86** (5/5, win) | 92.6 us | **2.19** (0/5, loss) | 11.86 ms | **0.02** (5/5, win) | 2,293 agree |
| u/ci/el | 340.5 us | 12,317 MB/s | 362.8 us | **0.94** (5/5, win) | 1.63 ms | **0.21** (5/5, win) | 4.73 ms | **0.07** (5/5, win) | 1,042 agree |
| u/ci/alt | 467.8 us | 8,966 MB/s | 591.3 us | **0.79** (5/5, win) | 2.79 ms | **0.17** (5/5, win) | 5.47 ms | **0.09** (5/5, win) | 5,291 agree |
| u/ci/alt-ru | 759.3 us | 2,762 MB/s | 1.24 ms | **0.62** (5/5, win) | 3.90 ms | **0.19** (5/5, win) | 30.36 ms | **0.03** (5/5, win) | 8,747 agree |
| u/alt/ru | 285.0 us | 7,358 MB/s | 453.6 us | **0.63** (5/5, win) | 1.41 ms | **0.20** (5/5, win) | 22.02 ms | **0.01** (5/5, win) | 10,959 agree |
| u/alt/mixed | 408.1 us | 10,278 MB/s | 475.6 us | **0.86** (5/5, win) | 2.10 ms | **0.20** (5/5, win) | 25.88 ms | **0.02** (5/5, win) | 5,193 agree |
| u/word/uni | 7.61 ms | 551 MB/s | 13.88 ms | **0.55** (5/5, win) | 10.37 ms | **0.73** (5/5, win) | 27.76 ms | **0.27** (5/5, win) | 544,932 agree (PCRE2 count differs) |
| u/word/ru | 4.06 ms | 517 MB/s | 6.55 ms | **0.62** (5/5, win) | 4.02 ms | **1.01** (1/5, tie) | 11.25 ms | **0.36** (5/5, win) | 247,271 agree (PCRE2 count differs) |
| u/word/zh | 2.91 ms | 721 MB/s | 4.50 ms | **0.64** (5/5, win) | 3.18 ms | **0.91** (5/5, win) | 9.45 ms | **0.31** (5/5, win) | 195,485 agree (PCRE2 count differs) |
| u/word/bounded | 15.86 ms | 264 MB/s | 107.49 ms | **0.15** (5/5, win) | 14.82 ms | **1.07** (0/5, loss) | 34.91 ms | **0.46** (5/5, win) | 544,932 agree (PCRE2 count differs) |
| u/letter/uni | 7.98 ms | 526 MB/s | 14.36 ms | **0.55** (5/5, win) | 10.49 ms | **0.76** (5/5, win) | 28.69 ms | **0.27** (5/5, win) | 553,161 agree |
| u/letter/greek | 3.95 ms | 1,063 MB/s | 5.38 ms | **0.74** (5/5, win) | 6.97 ms | **0.57** (5/5, win) | 33.88 ms | **0.12** (5/5, win) | 62,287 agree |
| u/letter/cyrillic | 5.15 ms | 814 MB/s | 6.70 ms | **0.76** (5/5, win) | 7.01 ms | **0.74** (5/5, win) | 32.52 ms | **0.16** (5/5, win) | 121,602 agree |
| u/letter/han | 4.64 ms | 904 MB/s | 5.15 ms | **0.90** (5/5, win) | 7.24 ms | **0.64** (5/5, win) | 34.72 ms | **0.13** (5/5, win) | 30,647 agree (PCRE2 count differs) |
| u/letter/upper | 6.00 ms | 699 MB/s | 6.49 ms | **0.93** (5/5, win) | 7.09 ms | **0.85** (5/5, win) | 32.17 ms | **0.19** (5/5, win) | 61,501 agree |
| u/digit/uni | 4.85 ms | 865 MB/s | 5.19 ms | **0.94** (5/5, win) | 6.82 ms | **0.71** (5/5, win) | 33.70 ms | **0.14** (5/5, win) | 11,982 agree |
| u/space/uni | 7.60 ms | 552 MB/s | 12.61 ms | **0.61** (5/5, win) | 12.17 ms | **0.62** (5/5, win) | 43.98 ms | **0.17** (5/5, win) | 542,909 agree |
| u/nonspace/uni | 7.44 ms | 564 MB/s | 13.79 ms | **0.54** (5/5, win) | 10.86 ms | **0.68** (5/5, win) | 25.11 ms | **0.30** (5/5, win) | 542,910 agree |
| u/dot/uni | 17.42 ms | 241 MB/s | 22.68 ms | **0.77** (5/5, win) | 19.52 ms | **0.89** (5/5, win) | 63.27 ms | **0.28** (5/5, win) | 2,620,360 agree |
| u/extract/email | 71.5 us | 58,696 MB/s | 75.9 us | **0.94** (5/5, win) | 5.92 ms | **0.01** (5/5, win) | 59.53 ms | **0.00** (5/5, win) | 793 agree |
| u/extract/date | 64.8 us | 64,736 MB/s | 68.5 us | **0.95** (5/5, tie) | 6.52 ms | **0.01** (5/5, win) | 33.32 ms | **0.00** (5/5, win) | 964 agree |
| u/extract/ident | 15.52 ms | 270 MB/s | 103.66 ms | **0.15** (5/5, win) | 14.84 ms | **1.05** (0/5, loss) | 37.85 ms | **0.41** (5/5, win) | 495,807 agree (PCRE2 count differs) |
| u/extract/suffix | 5.40 ms | 389 MB/s | 41.66 ms | **0.13** (5/5, win) | 3.37 ms | **1.60** (0/5, loss) | 36.01 ms | **0.15** (5/5, win) | 0 agree |
| u/extract/cap-name | 10.28 ms | 408 MB/s | 61.44 ms | **0.17** (5/5, win) | 13.92 ms | **0.74** (5/5, win) | 40.89 ms | **0.25** (5/5, win) | 61,501 agree |
| u/sparse/emoji | 159.7 us | 26,269 MB/s | 3.49 ms | **0.05** (5/5, win) | 6.36 ms | **0.03** (5/5, win) | 32.66 ms | **0.00** (5/5, win) | 5,202 agree |
| u/none/words | 4.93 ms | 851 MB/s | 5.21 ms | **0.95** (5/5, win) | 14.41 ms | **0.34** (5/5, win) | 45.36 ms | **0.11** (5/5, win) | 33 agree |
| u/none/greek | 683.0 us | 3,070 MB/s | 731.6 us | **0.94** (5/5, win) | 3.33 ms | **0.20** (5/5, win) | 16.02 ms | **0.04** (5/5, win) | 0 agree |
| u/spans/word | 10.59 ms | 396 MB/s | 21.04 ms | **0.50** (5/5, win) | 11.03 ms | **0.96** (5/5, tie) | 29.02 ms | **0.36** (5/5, win) | 544,932 agree (PCRE2 count differs) |
| u/spans/ru | 5.36 ms | 391 MB/s | 9.62 ms | **0.55** (5/5, win) | 4.47 ms | **1.20** (0/5, loss) | 11.90 ms | **0.45** (5/5, win) | 247,271 agree (PCRE2 count differs) |
| u/spans/ci | 190.3 us | 22,037 MB/s | 415.2 us | **0.46** (5/5, win) | 1.89 ms | **0.10** (5/5, win) | 2.72 ms | **0.07** (5/5, win) | 1,749 agree |
| u/captures/pair | 51.89 ms | 81 MB/s | 55.47 ms | **0.94** (5/5, win) | 9.89 ms | **5.25** (0/5, loss) | 31.96 ms | **1.62** (0/5, loss) | 252,311 agree (PCRE2 count differs) |
| u/captures/name | 5.63 ms | 745 MB/s | 5.96 ms | **0.94** (5/5, win) | 7.64 ms | **0.73** (5/5, win) | 47.00 ms | **0.12** (5/5, win) | 3,515 agree |
| u/captures/date | 95.2 us | 44,073 MB/s | 106.3 us | **0.89** (5/5, win) | 7.16 ms | **0.01** (5/5, win) | 45.10 ms | **0.00** (5/5, win) | 964 agree |
| u/redos/nested-30 | 6 ns | 5,000 MB/s | 16 ns | **0.38** (5/5, win) | 7 ns | **0.86** (5/5, win) | 12 ns | **0.46** (5/5, win) | 0 agree |
| u/redos/nested-1000 | 13 ns | 76,923 MB/s | 245 ns | **0.05** (5/5, win) | 22 ns | **0.59** (5/5, win) | 28 ns | **0.46** (5/5, win) | 0 agree |
| u/redos/alt-30 | 5 ns | 6,000 MB/s | 16 ns | **0.31** (5/5, win) | 8 ns | **0.62** (5/5, win) | 13 ns | **0.38** (5/5, win) | 0 agree |
| u/compile/word | 46.8 us |  | 104.1 us | **0.45** (5/5, win) | 1.0 us | **46.79** (0/5, loss) | 83 ns | **563.76** (0/5, loss) | 1 agree |
| u/compile/letter | 41.6 us |  | 90.2 us | **0.46** (5/5, win) | 1.0 us | **40.07** (0/5, loss) | 83 ns | **501.51** (0/5, loss) | 1 agree |
| u/compile/ci | 3.8 us |  | 51.8 us | **0.07** (5/5, win) | 2.6 us | **1.44** (0/5, loss) | 250 ns | **15.00** (0/5, loss) | 1 agree |
| u/compile/scripts | 7.0 us |  | 24.5 us | **0.29** (5/5, win) | 2.6 us | **2.57** (0/5, loss) | 1.5 us | **4.36** (0/5, loss) | 1 agree |
| u/compile/ident | 84.2 us |  | 254.4 us | **0.33** (5/5, win) | 3.0 us | **27.35** (0/5, loss) | 1.2 us | **69.67** (0/5, loss) | 1 agree |

## WebAssembly

The count and is_match rows of both suites on both wasm builds (Node 24, V8). "direct /
LLVM" is the paired ratio of the two.

| row | clever wasm --direct | clever wasm (LLVM) | direct / LLVM | native C |
|---|---:|---:|---|---:|
| literal/common | 1.16 ms | 194.0 us | **5.97** (0/5) | 117.9 us |
| literal/word | 817.0 us | 49.1 us | **17.11** (0/5) | 36.0 us |
| literal/rare | 780.8 us | 36.4 us | **21.47** (0/5) | 27.5 us |
| literal/phrase | 835.6 us | 40.1 us | **20.67** (0/5) | 29.7 us |
| literal/none | 785.8 us | 34.3 us | **23.03** (0/5) | 26.1 us |
| literal/ci | 1.03 ms | 55.6 us | **18.56** (0/5) | 47.8 us |
| literal/code | 2.18 ms | 106.6 us | **20.48** (0/5) | 80.2 us |
| alt/3 | 19.53 ms | 11.32 ms | **1.72** (0/5) | 154.6 us |
| alt/10 | 26.25 ms | 15.21 ms | **1.72** (0/5) | 212.3 us |
| alt/keywords | 75.39 ms | 45.73 ms | **1.65** (0/5) | 2.12 ms |
| alt/ci | 52.43 ms | 30.60 ms | **1.71** (0/5) | 523.5 us |
| extract/email | 2.75 ms | 1.42 ms | **1.93** (0/5) | 896.3 us |
| extract/url | 3.31 ms | 946.5 us | **3.39** (0/5) | 689.6 us |
| extract/ipv4 | 19.33 ms | 5.18 ms | **3.72** (0/5) | 3.51 ms |
| extract/date | 2.55 ms | 831.0 us | **3.08** (0/5) | 573.7 us |
| extract/timestamp | 2.73 ms | 1.04 ms | **2.63** (0/5) | 683.8 us |
| extract/hex | 2.98 ms | 481.2 us | **6.21** (0/5) | 358.5 us |
| extract/ident | 12.51 ms | 9.93 ms | **1.25** (0/5) | 8.30 ms |
| extract/json-key | 4.22 ms | 3.16 ms | **1.33** (0/5) | 1.73 ms |
| extract/number | 10.47 ms | 5.71 ms | **1.84** (0/5) | 4.01 ms |
| dense/word | 3.82 ms | 3.11 ms | **1.23** (0/5) | 2.86 ms |
| dense/lower | 3.68 ms | 2.95 ms | **1.25** (0/5) | 2.68 ms |
| dense/space | 3.08 ms | 2.24 ms | **1.38** (0/5) | 1.99 ms |
| sparse/year | 1.53 ms | 402.7 us | **3.75** (0/5) | 456.9 us |
| sparse/ing | 3.12 ms | 3.08 ms | **1.01** (0/5) | 1.85 ms |
| sparse/heading | 432.0 us | 58.0 us | **7.65** (0/5) | 37.3 us |
| none/digits | 1.52 ms | 401.6 us | **3.76** (0/5) | 451.6 us |
| none/random | 7.48 ms | 4.81 ms | **1.56** (0/5) | 3.78 ms |
| none/ismatch | 7.14 ms | 4.72 ms | **1.51** (0/5) | 3.74 ms |
| redos/nested-20 | 48 ns | 36 ns | **1.35** (0/5) | 9 ns |
| redos/nested-25 | 49 ns | 35 ns | **1.40** (0/5) | 9 ns |
| redos/nested-30 | 48 ns | 35 ns | **1.37** (0/5) | 9 ns |
| redos/nested-100 | 72 ns | 36 ns | **2.00** (0/5) | 11 ns |
| redos/nested-1000 | 273 ns | 43 ns | **6.35** (0/5) | 17 ns |
| redos/nested-10000 | 2.3 us | 122 ns | **18.70** (0/5) | 91 ns |
| redos/alt-20 | 48 ns | 35 ns | **1.37** (0/5) | 10 ns |
| redos/alt-30 | 48 ns | 35 ns | **1.37** (0/5) | 10 ns |
| redos/alt-100 | 72 ns | 35 ns | **2.00** (0/5) | 11 ns |
| redos/alt-10000 | 2.3 us | 122 ns | **18.82** (0/5) | 91 ns |
| redos/optional-20 | 40 ns | 37 ns | **1.08** (0/5) | 12 ns |
| redos/optional-25 | 42 ns | 39 ns | **1.08** (0/5) | 13 ns |
| redos/optional-30 | 44 ns | 40 ns | **1.10** (0/5) | 14 ns |
| redos/optional-100 | 77 ns | 66 ns | **1.17** (0/5) | 32 ns |
| u/literal/ru | 1.05 ms | 46.1 us | **22.99** (0/5) | 35.2 us |
| u/literal/zh | 1.20 ms | 117.0 us | **10.48** (0/5) | 89.2 us |
| u/literal/el | 2.16 ms | 109.6 us | **19.69** (0/5) | 84.5 us |
| u/literal/en | 2.16 ms | 91.6 us | **23.50** (0/5) | 70.0 us |
| u/literal/none | 2.16 ms | 92.1 us | **23.30** (0/5) | 69.6 us |
| u/ci/en | 2.87 ms | 193.8 us | **14.77** (0/5) | 166.7 us |
| u/ci/ru | 17.46 ms | 10.16 ms | **1.71** (0/5) | 202.0 us |
| u/ci/el | 34.96 ms | 20.33 ms | **1.71** (0/5) | 340.5 us |
| u/ci/alt | 52.26 ms | 30.21 ms | **1.72** (0/5) | 467.8 us |
| u/ci/alt-ru | 18.97 ms | 11.48 ms | **1.66** (0/5) | 759.3 us |
| u/alt/ru | 17.50 ms | 10.41 ms | **1.68** (0/5) | 285.0 us |
| u/alt/mixed | 35.11 ms | 20.61 ms | **1.70** (0/5) | 408.1 us |
| u/word/uni | 15.70 ms | 11.12 ms | **1.41** (0/5) | 7.61 ms |
| u/word/ru | 8.38 ms | 5.36 ms | **1.56** (0/5) | 4.06 ms |
| u/word/zh | 6.18 ms | 4.26 ms | **1.44** (0/5) | 2.91 ms |
| u/word/bounded | 25.65 ms | 18.28 ms | **1.40** (0/5) | 15.86 ms |
| u/letter/uni | 16.07 ms | 11.54 ms | **1.39** (0/5) | 7.98 ms |
| u/letter/greek | 6.11 ms | 5.99 ms | **1.02** (0/5) | 3.95 ms |
| u/letter/cyrillic | 8.62 ms | 8.52 ms | **1.01** (1/5) | 5.15 ms |
| u/letter/han | 7.50 ms | 7.47 ms | **1.00** (2/5) | 4.64 ms |
| u/letter/upper | 9.89 ms | 9.71 ms | **1.02** (1/5) | 6.00 ms |
| u/digit/uni | 7.95 ms | 7.99 ms | **1.00** (2/5) | 4.85 ms |
| u/space/uni | 12.20 ms | 10.37 ms | **1.18** (0/5) | 7.60 ms |
| u/nonspace/uni | 15.50 ms | 10.88 ms | **1.42** (0/5) | 7.44 ms |
| u/dot/uni | 33.06 ms | 24.62 ms | **1.34** (0/5) | 17.42 ms |
| u/extract/email | 1.06 ms | 85.4 us | **12.41** (0/5) | 71.5 us |
| u/extract/date | 1.05 ms | 74.7 us | **13.94** (0/5) | 64.8 us |
| u/extract/ident | 24.88 ms | 18.09 ms | **1.38** (0/5) | 15.52 ms |
| u/extract/suffix | 8.22 ms | 5.59 ms | **1.47** (0/5) | 5.40 ms |
| u/extract/cap-name | 15.71 ms | 11.76 ms | **1.33** (0/5) | 10.28 ms |
| u/sparse/emoji | 2.34 ms | 212.5 us | **11.04** (0/5) | 159.7 us |
| u/none/words | 8.08 ms | 7.86 ms | **1.01** (2/5) | 4.93 ms |
| u/none/greek | 1.25 ms | 907.4 us | **1.38** (0/5) | 683.0 us |
| u/redos/nested-30 | 42 ns | 28 ns | **1.50** (0/5) | 6 ns |
| u/redos/nested-1000 | 269 ns | 37 ns | **7.27** (0/5) | 13 ns |
| u/redos/alt-30 | 42 ns | 28 ns | **1.45** (0/5) | 5 ns |

## Where clever-regex does not win, and why

- **PCRE mode, patterns whose regular part matches nearly everywhere** (round 4:
  `\b(\w+)\s+\1\b` 3.87, `(["'])[^"']*\1` 7.46, `(?<!\d)\d{3}(?!\d)` 3.00,
  `duration=\K\d+` 4.12 against PCRE2's JIT): each candidate of the over-approximation
  costs a forward and a reverse lazy-DFA search before the backtracker starts there, and
  here nearly every candidate is one; PCRE2's JIT runs the pattern at each position
  directly. Running the backtracker straight from the prefilter's candidates, without the
  DFA passes, when the over-approximation is that dense would close most of it.

- **`alt/10`** (`proof|kernel|…|memory` on prose, a tie at 0.96; 0.92 in round 2) and
  **`spans/alt`** (`Clever|Rust|Lean`, every span; 0.99, 0.95 in round 2): Teddy's scan over
  the prose between matches. Since round 3 the count export, into which clang inlines the
  scan, holds more strategies, and clang now reloads all eight Teddy tables from the stack
  on every 16-byte block (four in round 2). Two restructurings did not recover it ("Tried
  and rejected").
- **`captures/email`** (`([A-Za-z0-9._%+-]+)@([A-Za-z0-9.-]+)` on logs, 0.96; 0.92–0.93
  in the two runs before): the captures engine's work per match, within this run's noise
  of Rust's.
- **`u/extract/date`** (0.95; `u/extract/email` 0.94): a memchr scan for `-` or `@` is
  nearly all the work of both engines (59–65 GB/s); the candidates are few.
- **PCRE2's JIT on short structured matches** (URLs, timestamps, JSON keys, numbers, two
  captures rows): a JIT-compiled backtracker that succeeds where it starts
  does less per match than a lazy DFA's forward scan (and a reverse one, or a captures
  engine, after it). On `u/ci/ru` (`(?i)шерлок`, 2.19) and `u/extract/suffix` (`\w+ость\b`,
  no match, 1.60) PCRE2's JIT is faster too: there clever-regex runs Teddy over the 16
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
