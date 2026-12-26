# clever-json

A JSON (RFC 8259) validator, minifier, parser, query engine, string unescaper, number
parser and serializer, written in [Clever](../cleverlang) after simdjson's two-stage design.
It compiles to one C file with a plain C ABI and to WebAssembly, by the LLVM route (SIMD128,
from a wasm-specific stage 1) or by Clever's own emitter.

- **Total on untrusted input.** All 22 exports are `@noabort(strict)`: no trap site after
  optimization, no allocation, no stack check, no host call. Every build proves it
  (`clever prove`, `clever c --require-noabort`). `tools/sites.py` finds no trap site for C
  or wasm, and the emitted C has no trap call. The caller provides every buffer, and a short
  buffer is an error result, never a write past it. There is no `unsafe`.
- **RFC 8259, with every choice made from the references.** The suite results: all 95
  `y_` cases of JSONTestSuite accepted, all 188 `n_` cases rejected, and each of the 35 `i_`
  cases decided as all four reference libraries agree (docs/DESIGN.md, tests/policy.md).
  Lone surrogates, numbers beyond the doubles, the BOM and nesting past 1024 are rejected.
  Integers beyond 64 bits become the nearest double.
- **Exact numbers.** Integers that fit I64/U64 are kept exactly. Every other number becomes
  the correctly rounded double, however many digits it has: Eisel-Lemire, then a big-integer
  comparison when the 19-digit truncation is not enough. Doubles are written back as the
  shortest text that reads back exactly (Schubfach). The writer's output is Python's
  `json.dumps(v, separators=(',', ':'), ensure_ascii=False)` byte for byte.
- **Proven laws.** 15 laws are proven by the Clever kernel with the standard axioms only.
  They cover stage 1's escaped-character mask, the 8- and 4-byte SWAR digit scanners, the
  SWAR 4-hex decoder, the string quote-before-backslash test, the unescaper's fast-path
  filter, the character and pre-shifted hex tables, the result encoding and the tape words.
  6 more are tested (among them `eight_digits`, `four_digits`, and the wasm build's de Bruijn
  bit counts). The UTF-8 validation, the number conversions and the grammar are tested, not
  proven. docs/DESIGN.md lists them.
- **Tested against everyone.** An independent model (tests/model.py) is checked on 210,000
  generated and corpus inputs, natively, under ASan/UBSan and through both wasm routes.
  simdjson, yyjson, serde_json and sonic-rs run on the same inputs.
- **Speed.** BENCHMARKS.md has every row against all four libraries, wins and losses, and
  the Round 1 through Round 5 comparisons. Against serde_json Clever is faster or tied on all
  18 rows (17W/1T/0L), and against sonic-rs on 17 of 18 (15W/2T/1L). Against simdjson 5.2.0
  it wins or ties **all six native DOM parse rows** (1W/5T/0L, geomean 1.037x faster:
  `gsoc-2018` 0.75x, `canada` 0.99x, `citm_catalog` 1.01x, `twitter` 1.02x, `twitterescaped`
  1.02x, `github_events` 1.04x) and **sweeps all six roundtrip rows** (6W/0T/0L, 0.80x to
  0.91x), for 13W/8T/3L overall. Against yyjson 0.12.0 it wins 4 of 6 native parse rows
  (4W/1T/1L) and 11W/1T/6L overall. **It still trails simdjson on 3 of 24 rows (`citm_catalog`
  validate 1.07x, `twitter` minify 1.13x, `github_events` minify 1.06x) and yyjson on
  roundtrip on five of six files.** In wasm the SIMD128 module parses at 0.98 to 2.39 GB/s
  (1.40x to 1.86x faster than V8 `JSON.parse`, and 0.90x to 1.69x pool-allocated emscripten
  yyjson).

## Layout

| Path | What |
|---|---|
| `json/` | the Clever package `json`: `stage1` (64-byte vector masks), `utf8`, `bits` and `target` (bit counts per target), `validate`, `grammar`, `minify`, `strings`, `number`, `exact`, `tape`, `write`, `tables_write` (generated), `query`, `unescape`, `laws`, `chars`; the exports are in `json.clvr` |
| `wasm/` | the wasm build's files: `stage1` and `utf8` by SIMD128 compares instead of table lookups, `target` (de Bruijn bit counts); `tools/wasm_pkg.sh` puts them in place of json/'s namesakes |
| `include/` | the C header; the gate regenerates it byte for byte |
| `bindings/` | Python, Rust, JavaScript, Java and Go wrappers |
| `out/dist/` | not checked in: `tools/dist.sh` builds `clever_json.c`, `clever_json.wasm` (`--direct`) and `clever_json.simd.wasm` (LLVM, from the wasm package) |
| `tests/` | the gate (`run.sh`), the model, the differential test, the C and wasm drivers, the reference drivers (`ref/refs.cpp`), JSONTestSuite (vendored, MIT) |
| `bench/` | `c/bench.cpp` (Clever, simdjson, yyjson in one process), `rust/` (serde_json, sonic-rs), `wasm/` (`run.sh`), `run.py`, `report.py`, `compare.py` (round to round), `results/` |
| `tools/` | `clever.sh` (the pinned compiler), `heavy.sh` (the host lock), `wasm_pkg.sh` (the wasm package), `prove.sh`, `sites.py`, `obligations.sh`, `gen_tables.py`, `dist.sh`, `build_*.sh`, `fetch_deps.sh`, `pin_compiler.sh`, `ab.sh`, `ab2.sh` (two builds against each other) |
| `docs/DESIGN.md` | modules, the tape, the policy, how the code stays total, proven vs tested, the compiler's lessons |

## Use from C

Include [`include/clever_json.h`](include/clever_json.h) and link the library that
`python3 tools/ffi/ship.py formats/json` (from the repository root) builds straight from LLVM IR. It has
no dependencies. Python, Rust, JavaScript, Java and Go wrappers are in [`bindings/`](bindings/).

```c
#include "clever_json.h"

/* buffers, sized by the library; reuse them across documents */
size_t in = clever_json_idx_size(len), tn = clever_json_tape_size(len),
       sn = clever_json_strs_size(len), kn = clever_json_stack_size();
uint32_t *idx = malloc(4 * in); uint64_t *tape = malloc(8 * tn), *stack = malloc(8 * kn);
uint8_t *strs = malloc(sn);

/* buf holds the document and clever_json_padding() (64) more bytes of any value */
uint64_t words = clever_json_parse(buf, len + 64, len, idx, in, tape, tn, strs, sn, stack, kn);
if (clever_json_is_error(words)) { /* clever_json_error_code(words): a JE_ code */ }

/* /statuses/0/user/screen_name */
const char *ptr = "/statuses/0/user/screen_name";
uint8_t scratch[64];
uint64_t at = clever_json_pointer(tape, tn, words, strs, sn, (const uint8_t *)ptr, strlen(ptr),
                                  scratch, sizeof scratch);
/* tape[at] >> 56 == '"': the string is at strs + (tape[at] & 0xFFFFFFFFFFFFFF): a U32
   length, the bytes, a 0 */

/* back to minified JSON */
size_t wn = clever_json_write_size(len);
uint8_t *out = malloc(wn);
uint64_t n = clever_json_write(tape, tn, words, strs, sn, out, wn, stack, kn);
```

| export | what |
|---|---|
| `clever_json_validate(inp, idx, stack)` | 0, or the first error's code; no tape |
| `clever_json_minify(inp, out)` | the input without whitespace outside strings; validates nothing else, like simdjson's minify |
| `clever_json_parse(buf, len, idx, tape, strs, stack)` | the tape (docs/DESIGN.md has its format): the number of words, or an error |
| `clever_json_write(tape, words, strs, out, stack)` | a tape back to minified JSON |
| `clever_json_skip`, `_find`, `_index`, `_pointer` | the value after a value; an object member by key; an array element; JSON Pointer (RFC 6901). Each returns a tape index, `err(15)` (not found), or an error. The tape is checked, never trusted |
| `clever_json_unescape(src, dst)` | one string's contents (between its quotes), unescaped and validated |
| `clever_json_parse_number(src, out, ws)` | one number's text as two tape words, exactly |
| `clever_json_*_size`, `_padding`, `_max_len` | buffer sizes |
| `clever_json_is_error(r)`, `clever_json_error_code(r)` | results that are sizes carry errors as `2^64 - code` |

Error codes (`json/chars.clvr`):

| code | name | meaning |
|---|---|---|
| 1 | CAPACITY | a buffer is short |
| 2 | TOO_LARGE | the input is 2 GiB - 64 bytes or longer |
| 3 | UTF8 | the input is not UTF-8 |
| 4 | CONTROL | a raw control character inside a string |
| 5 | ESCAPE | a bad escape |
| 6 | SURROGATE | a `\u` surrogate that is not half of a pair |
| 7 | UNCLOSED | the input ends inside a string |
| 8 | SYNTAX | not the grammar: empty, a wrong token, trailing tokens |
| 9 | NUMBER | a malformed number |
| 10 | NUMBER_RANGE | a number beyond the doubles |
| 11 | LITERAL | a malformed `true`/`false`/`null` |
| 12 | DEPTH | more than 1024 nested arrays and objects |
| 13 | POINTER | a malformed JSON Pointer |
| 14 | TAPE | a tape this library did not write |
| 15 | NOT_FOUND | (queries) no such member or element |

## Use from WebAssembly

`out/dist/clever_json.wasm` imports nothing and exports `memory`, `__heap_base` and the
functions above. A buffer argument is a pointer into `memory` and a `BigInt` length.
`tests/wasm/run.mjs` shows the whole layout. Run it under `node --no-maglev`: Node 24's
Maglev hangs at teardown on these modules. `clever_json.simd.wasm` (the LLVM route, SIMD128)
parses at 0.97 to 2.27 GB/s (1.37x to 1.55x V8 `JSON.parse`; 1.11x pool-allocated emscripten
yyjson on twitter); `clever_json.wasm` (`--direct`) at 0.26 to 0.34 GB/s. BENCHMARKS.md has
the numbers and docs/DESIGN.md the reasons.

## Tests

`tests/run.sh` is the gate (`--full` for 210,000 differential inputs). It checks:

1. **Obligations.** `clever prove` of the package and of the laws; the `@noabort` lines
   exactly as `tests/noabort.expect` has them; `--require-noabort`; no trap site for C or
   wasm; no trap call in the C; the tested laws run under `clever test`.
2. **JSONTestSuite.** All 318 cases through validate and through parse.
3. **Differential** (tests/difftest.py). Inputs are the suite, simdjson-data's corpus,
   generated documents, mutations, truncations, every length and alignment of a document,
   nesting to 3,000, backslash runs, number arrays with exact halfway points, and
   random-bit doubles. On every input, parse (canonical tokens), validate, minify and write
   must equal the model's. Every value of every valid input must be found again by its JSON
   Pointer, and string bodies and numbers go through the standalone exports. All of this
   runs at -O2 and under ASan/UBSan, every input ending at an inaccessible page. The four
   reference libraries are compared with the model, and every difference must be
   classified (tests/difftest.py lists the documented classes).
4. **Wasm.** Both routes on the same inputs, under `node --no-maglev`.
5. **include/.** It is current, and the generated C builds against it with `-Wall -Werror`.

Needs clang, node, python3, cargo (offline) and `deps/` (`tools/fetch_deps.sh`: simdjson
5.2.0, yyjson 0.12.0, simdjson-data; the Rust crates come from the local cargo cache).
`tools/pin_compiler.sh` copies the cleverlang build this repository is measured with into
`deps/clever`. Heavy steps take the host lock shared with cleverlang (`tools/heavy.sh`).

## Provenance

The stage 1 and stage 2 code started as `bench/json/json.clvr` in the cleverlang repository
(commit 1e23a4d5). It was correct but not total: 403 trap sites were left after
optimization. NOTICE has the attributions: simdutf's UTF-8 tables, and simdjson's stage 1
formulas, from which no code was copied. The writer's digit routine and Schubfach's table
follow cleverlang std's floattext, and the table is regenerated here and checked against
it.
