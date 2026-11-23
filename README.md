# clever-regex

A regular expression engine written in [Clever](../cleverlang), with no `unsafe`, with the
syntax and the match semantics of Rust's `regex` crate (its bytes API with Unicode mode
off). It compiles to C with a plain C ABI (`clever header`) and to WebAssembly, through
LLVM or Clever's verified direct emitter.

- **Linear time, no ReDoS.** No search backtracks without a bound: lazy DFAs, a one-pass
  DFA, a bounded backtracker and a PikeVM, all O(haystack × pattern). `(a+)+b`,
  `(a|aa)+b` and `^(a?){n}a{n}$` take time linear in the haystack (BENCHMARKS.md, ReDoS
  rows; PCRE2 hits its match limit on the last from n = 25).
- **Total on untrusted input.** Every export is `@noabort(strict)`: on every build the
  compiler checks that no bounds, overflow, shift or unwrap trap site is left, that nothing
  allocates, recurses or calls the host. Invalid patterns are error values; a corrupted
  program or workspace gives wrong answers, never a crash (tested under ASan/UBSan).
- **Rust's answers.** Accept/reject, group counts, `is_match`, every match span of
  `find_iter`, and the captures of `captures_iter` agree with Rust `regex` 1.13.2 on
  hand-written edge cases and 240,000 generated patterns with haystacks: 0 differences
  outside the documented ones (Unicode and CRLF modes are rejected, group names are ASCII,
  the NFA size limit differs: docs/DESIGN.md, `tests/known.txt`).
- **Proven laws.** 14 laws are proven by the Clever kernel, among them that the lazy DFA's
  one-load-per-byte loop can never index outside its table, that the SIMD
  case-insensitive compare accepts exactly a letter's two cases, and that the SIMD word-byte
  test is exactly the word bytes (docs/DESIGN.md).
- **Speed.** SIMD prefilters (`Vec<U8, 16>`: NEON CMEQ/TBL) for literals, literal sets
  (Teddy) and byte sets, which skip candidates a leading `\b` rules out; regex-automata's
  strategies (reverse inner literal, reverse anchored, one-pass captures); and searches
  that need no automaton or no reverse pass (`\w+`, `\b[A-Za-z_]\w*\b`, `(?m)^#+ .*$`, a
  class run before an inner literal). BENCHMARKS.md compares it with Rust `regex` and PCRE2
  (JIT and interpreter), row by row, wins and losses.

## Use from C

Copy `dist/clever_regex.c` and `dist/clever_regex.h` into your project: one translation
unit, no dependencies, no allocation.

```c
#include "clever_regex.h"

uint64_t cap = clever_regex_compile_size();          /* 5 MiB of scratch, reusable */
uint8_t *buf = malloc(cap);
uint64_t len = clever_regex_compile(buf, cap, (const uint8_t *)"(\\w+)@(\\w+)", 11, 0);
if (clever_regex_is_error(len)) { /* clever_regex_error_code(len): the reason */ }
uint8_t *prog = malloc(len); memcpy(prog, buf, len);  /* the program: a few KiB */

uint64_t wlen = clever_regex_ws_size(prog, len);      /* a search workspace, reusable */
uint8_t *ws = calloc(1, wlen);

uint64_t n = clever_regex_count(prog, len, hay, hay_len, ws, wlen);
uint64_t span[2];
if (clever_regex_find_at(prog, len, hay, hay_len, 0, (uint8_t *)span, 16, ws, wlen) == 1) { /* span[0], span[1] */ }
```

| function | what |
|---|---|
| `clever_regex_compile_size()` | bytes of the compile buffer |
| `clever_regex_compile(buf, cap, pat, pat_len, flags)` | compile; the program is the first `result` bytes of `buf` |
| `clever_regex_ws_size(prog, len)` | bytes of workspace the program needs |
| `clever_regex_group_count(prog, len)` | capture groups, group 0 (the whole match) included |
| `clever_regex_is_match(prog, len, hay, hay_len, ws, ws_len)` | 1 or 0 |
| `clever_regex_find_at(prog, .., hay, .., at, span, 16, ws, ..)` | 1 and `span` = start, end (LE U64), or 0 |
| `clever_regex_find_next(prog, .., hay, .., iter, 16, span, 16, ws, ..)` | `find_iter`: `iter` is 16 zeroed bytes of state; 1 per match, then 0 |
| `clever_regex_count(prog, .., hay, .., ws, ..)` | the number of `find_iter` matches |
| `clever_regex_captures_at(prog, .., hay, .., at, slots, slots_len, ws, ..)` | 1 and 2 LE U64 per group (start, end; all ones when the group did not take part), or 0 |
| `clever_regex_is_error(r)`, `clever_regex_error_code(r)` | a result is a value or `(uint64_t)-code` |

`flags`: 1 `(?i)`, 2 `(?m)`, 4 `(?s)`, 8 `(?U)`, 16 `(?x)`. Haystacks are bytes; offsets
are byte offsets. A workspace serves one search at a time; it can be reused across
searches and across programs (it resets its caches when the program changes). Nothing is
freed by the library: the caller owns every buffer.

## Use from WebAssembly

`dist/clever_regex.wasm` (`clever wasm --direct`) exports the same functions and its
memory; a `&Bytes` parameter is an (i32 pointer, i64 length) pair into that memory above
`__heap_base`, U64 is i64. `tests/wasm/check.mjs` and `bench/wasm/bench.mjs` show the
calls.

## Syntax

regex-syntax 0.8's, without Unicode: literals and escapes (`\n \t \xHH \x{..} \u.. \U..`,
punctuation), `.`, classes (`[a-z]`, `[^..]`, nesting, `&& -- ~~`, `[:alpha:]`, `\d \s \w`
and negations, ASCII), alternation, groups (`(..)`, `(?:..)`, `(?P<n>..)`, `(?<n>..)`,
`(?flags:..)`), repetitions `* + ? {m} {m,} {m,n}` and lazy forms, anchors `^ $ \A \z`,
word boundaries `\b \B \< \> \b{start} \b{end} \b{start-half} \b{end-half}`, flags
`i m s U x`. Leftmost-first matching; `find_iter`'s rule for empty matches.

## Layout

| path | what |
|---|---|
| `src/` | the Clever package `regex` (docs/DESIGN.md lists the modules) |
| `tests/` | the gate (`tests/run.sh`), the Rust oracle (`tests/oracle`), the C and wasm checkers, hand-written cases, known differences |
| `bench/` | rows, corpora, the C (clever, PCRE2), Rust and wasm harnesses, the runner and the report; `bench/results/` the raw logs |
| `tools/` | `clever.sh` (which compiler), `heavy.sh` (the host lock), `prove.sh`, `sites.py` (trap sites), `dist.sh`, `rank.py` |
| `dist/` | the drop-in files (regenerated by `tools/dist.sh`, checked by the gate) |
| `docs/DESIGN.md` | design, memory, strategies, how totality is ensured, proven vs tested, differences |

## Build

```sh
tools/clever.sh c src/api.clv --require-noabort -o regex.c    # C
tools/clever.sh header src/api.clv -o clever_regex.h
tools/clever.sh wasm src/api.clv --direct -o regex.wasm        # Wasm 2.0, direct emitter
tools/dist.sh                                                  # dist/: all three
```

`tools/clever.sh` runs `$CLEVER_BIN` if set, else `clever` on `PATH`, else
`../cleverlang/.lake/build/bin/clever`.

## Tests

`tests/run.sh` (a minute or two; `--full`: 240,000 generated cases everywhere):

1. **Obligations.** Every law proven; the exports' `@noabort(strict)` obligations exactly
   `tests/noabort.expect`; `--require-noabort` under `CLEVER_TV=strict` (translation
   validation of every optimized function); no trap site left.
2. **Rust's verdicts.** `tests/oracle` (Rust `regex` 1.13.2) writes the expected results
   of `tests/cases/*.txt` and of generated cases; `tests/c/check.c` compares every field
   at -O2 and under ASan/UBSan; `tests/c/edges.c` checks the C ABI's boundary cases and
   runs corrupted programs.
3. **Wasm.** The same cases through `clever wasm` (LLVM) and `clever wasm --direct`.
4. **dist/** regenerates byte for byte.

## Benchmarks

Against Rust `regex` 1.13.2 on an M5 Max (BENCHMARKS.md has every row, the method, the raw
logs and the round-to-round comparison): **54 wins, 1 tie, 0 losses** over 55 rows in round
2, against 39 wins, 7 ties and 9 losses in round 1. Literal search runs at 0.88–0.94 of
Rust's time (44–57 GB/s on uncommon literals), case-insensitive literals at 0.32, keyword
sets at 0.49–0.92, dense matches at 0.33–0.40, extraction at 0.54–0.92, every span of
`find_iter` at 0.43–0.75, captures at 0.53–0.85, compilation at 0.11–0.45, and 20–100-byte
ReDoS haystacks in 8–30 ns (0.32–0.92). The tie is `spans/alt` (0.95, a three-word
alternation's spans). Round 2's Teddy changes cost 1–4% on the literal-set rows, measured
against round 1's code. PCRE2's JIT is faster on four short-match extraction rows, two
captures rows and random bytes without a match; it backtracks exponentially on
`^(a?){n}a{n}$` and gives up at n = 25, where clever-regex takes 12 ns. `bench/run.sh`
reproduces the run (under the host lock, at low load).
