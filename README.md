# clever-yaml

YAML 1.2 to JSON and JSON to YAML in pure CleverLang, with **js-yaml 4.1.0's results**: the
same values, the same JSON text, the same YAML text, the same error reasons with the same
line and column. Built as a drop-in for the YAML tools of clevertools (YAML to JSON, JSON to
YAML, tidy YAML, validators), which use js-yaml.

- every export `@noabort(strict)`, proven: no trap, no allocation, no recursion; 0 `unsafe`
- the caller gives every buffer (sizes from the input's length; a short buffer is an error
  that says so, never an overrun)
- `dist/`: one C file with its header, and wasm by two routes (LLVM and Clever's own
  verified emitter), no imports; a JS wrapper with a js-yaml-like API
- tested against the official yaml-test-suite and js-yaml itself (README "Tests")
- in Node, 3.3-5.3x faster than js-yaml for YAML -> JSON, JSON -> YAML, dump, validate and
  tidy from 2 KB to 5 MB; 2.3-2.4x for load to a JS value (V8's JSON.parse is a third of
  it); 2.5-3.9x on a 1 KB config, 1.4x for its load (BENCHMARKS.md, losses included)

## What it reads

Everything js-yaml 4.1.0 reads with its default schema (`DEFAULT_SCHEMA`: YAML 1.2 core
plus js-yaml's YAML 1.1 types), because the loader is js-yaml's own algorithm (loader.js)
ported to an explicit-stack machine:

- block and flow collections, explicit `?` keys, complex keys (stringified as js-yaml does)
- every scalar style: plain, single- and double-quoted (all escapes, `\x`, `\u`, `\U`,
  surrogates), literal `|` and folded `>` with chomping (`-`, `+`) and explicit indentation
- anchors and aliases, merge keys `<<` (single and sequences of maps)
- tags `!!str !!int !!float !!bool !!null !!map !!seq !!set !!omap !!pairs !!binary
  !!timestamp !!merge`, verbatim `!<...>`, `%TAG` handles; js-yaml's resolution of plain
  scalars (`0x`, `0o`, `0b`, `_` separators, `.inf`, `.nan`, `~`, `true/false`, timestamps)
- multi-document streams (`---`, `...`), comments, `%YAML` and `%TAG` directives, a BOM
- the errors: every one of js-yaml's 56 reasons, with its mark (line, column, position in
  UTF-16 units as js-yaml counts them)

JSON output is `JSON.stringify(value, null, indent)`: number formatting (shortest
round-trip, JS's exponent rules), `-0` as `0`, NaN and infinities as `null`, timestamps as
`Date.toJSON()`, binary as js-yaml's array of bytes, `__proto__` as an own key, key order
with JS's integer-key-first rule.

YAML output is `yaml.dump(JSON.parse(text), { lineWidth: -1, noRefs: true })` (clevertools'
options): js-yaml's style choices for every string (plain, single-quoted, double-quoted
with escapes, literal block with indentation indicator and chomping), its key quoting, its
number printing.

## Limits (not in js-yaml)

| | clever-yaml | js-yaml |
|---|---|---|
| alias expansion | the JSON writer stops at `limit` values (default `16 x nodes + 2^20`): error 58 | none: a "billion laughs" document runs out of memory |
| nesting | 1000 levels: error 59 | a RangeError (stack overflow) at an engine-dependent depth |
| input size | below 2^31 bytes: error 62 | the engine's string limit |
| `%TAG` directives | 32 per document: error 68 | none |
| a node that contains itself (`&a [*a]`) | error 57 | `JSON.stringify` throws "circular structure" |

## Differences from js-yaml

- A mapping key that is a **timestamp** (`2001-12-14: x`) becomes the string
  `String(date)` in js-yaml, which is in the host's local time zone; clever-yaml writes it
  in UTC (what js-yaml gives with `TZ=UTC`). Values that are timestamps are ISO strings in
  both (`toJSON`), so only keys differ, and only outside UTC.
- `yaml.load` of a stream with no document returns `undefined`; clever-yaml reports error 60
  (the wrapper's `load` throws). `toJson(..., { all: true })` gives `[]` as `loadAll`.
- Inputs that are not UTF-8: js-yaml never sees them (the browser decodes first, with
  replacement characters); clever-yaml's byte API rejects them (error 61). The JS wrapper
  takes strings, so this does not arise there.

## The JS wrapper (dist/clever_yaml.mjs)

```js
import { createYaml } from "./clever_yaml.mjs";
const Y = createYaml(await (await fetch("clever_yaml.wasm")).arrayBuffer());

Y.toJson("a: 1")                     // { json: '{\n  "a": 1\n}' }
Y.toJson(text, { indent: 0, all: true, limit: 0 })
Y.toJson("a: [")                     // { error: { code, reason, line, column, position } }
Y.toYaml('{"a": 1}')                 // { yaml: "a: 1\n" }
Y.validate("a: [")                   // null, or { code, reason, line, column, position }
Y.validate(text, { all: true })      //   (yaml.load's verdict; all: yaml.loadAll's)
Y.tidy("{a: 1, b: [x]}")             // { yaml: "a: 1\nb:\n  - x\n" }: toJson + toYaml inside the module
Y.load(text)                         // a JS value, or throws (name "YAMLException", .reason, .line, .column)
Y.dump(value)                        // YAML text
```

`line` and `column` are 0-based, as js-yaml's `mark`. `validate` runs the loader alone (no
JSON written), so like `yaml.load` it accepts a node that contains itself. `tidy` equals
`yaml.dump(yaml.load(text), { lineWidth: -1, noRefs: true })` whenever the loaded values
are JSON's (a timestamp becomes its ISO string, binary its byte array, as in `toJson`).
A JS string with a lone surrogate (which UTF-8 cannot carry) is passed on as js-yaml sees
it: U+FFFE in YAML (non-printable at the same column), its `\u` escape in JSON text. The wrapper carves its buffers from
the module's memory once and regrows them when the library reports one is short.

## The C ABI (dist/clever_yaml.h)

Results are sizes or errors (`clever_yaml_is_error(r)`, `clever_yaml_error_code(r)`; codes
in `REASONS` of the wrapper and src/base.clvr).

```c
uint64_t n = len;
uint64_t *ws = malloc(8 * clever_yaml_ws_size(n));     // the tree (words)
uint8_t  *sb = malloc(clever_yaml_sb_size(n));         // decoded strings
uint8_t  *out = malloc(3 * n + 64);
uint64_t r = clever_yaml_to_json(src, n, ws, wn, sb, sbn, out, outn, flags, limit);
// flags & 15: JSON indent 0..10; flags & 16: every document as one array (loadAll)
// limit: most values the writer may write (0: the default bound)
// r: the JSON's length, or an error: 63 (ws short), 64 (sb short), 65 (out short:
// clever_yaml_needed(ws) is the size), or js-yaml's reason; then
// clever_yaml_error_line(ws), clever_yaml_error_column(ws, src), clever_yaml_error_position(ws, src)

uint64_t y = clever_yaml_json_to_yaml(json, n, ws, wn, sb, sbn, out, outn);
// YAML text; 66: not JSON (clever_yaml_json_error_pos(ws) is the byte)
```

`clever_yaml_load` and `clever_yaml_emit_json` split `to_json` in two (load once, write
with several indents). The default sizes are enough for every document seen in tests; the
retry on 63/64/65 covers the rest (a document of many tiny nodes, or alias-heavy output).

From Clever: `import yaml.*` with the package as a dependency (`[deps] yaml = { path =
".../clever-yaml/src" }`); tests/native is such a program.

## Layout

| file | |
|---|---|
| src/yaml.clvr | the exports |
| src/machine.clvr, cursor.clvr, scalars.clvr, props.clvr, maps.clvr | the loader (js-yaml's readers as states of one machine) |
| src/types.clvr, resolve.clvr, keys.clvr | tags, implicit resolution, key stringification, timestamps |
| src/json.clvr, jsnum.clvr, schubfach.clvr, schtab.clvr | the JSON writer and JS number printing |
| src/eisel.clvr, exact.clvr | decimal to double (Eisel-Lemire, exact big-integer fallback) |
| src/dump.clvr | JSON.parse and js-yaml's dump |
| src/base.clvr | errors, workspace layout, byte helpers |
| src/laws.clvr | the laws (README "Proofs") |
| tools/dist.sh | regenerates dist/ |

## Proofs

- Every export: `@noabort(strict)` obligations proven by `clever prove` (tests/noabort.expect
  lists them); `clever c --require-noabort`; no trap site left in the C or wasm builds.
- Laws (src/laws.clvr), proven by bit-blasting: error results round-trip and never collide
  with sizes; span packing round-trips; the JSON writer's 8-byte escape test is sound (a
  zero mask means every byte is copied verbatim) and never misses byte 0; surrogate pairs
  join inside Unicode.
- Tested, not proven: `u53Bits` equals the hardware integer-to-double conversion
  (tests/tested_laws.txt: the kernel has no such conversion; docs/COMPILER_ISSUES.md).
- Not proven: that the loader computes js-yaml's function. That is what the differential
  tests are for.

## Tests

`tests/run.sh` (the gate; `--full` for 10x the fuzzing) runs, on both wasm builds:

- the official **yaml-test-suite** (data-2022-01-17, cloned into tests/third_party on the
  first run): 402 cases; clever-yaml equals js-yaml on all 402 (values, error reasons and
  marks). js-yaml itself matches the suite's expectations on 321; so does clever-yaml, on
  the same ones.
- differential fuzzing vs js-yaml: mutated suite inputs and generated documents (20,000 per
  run; 200,000 with `--full`), every value, error reason and mark
- JSON to YAML: generated JSON (every string style trigger, numbers, keys, nesting) byte for
  byte js-yaml's dump
- large documents both ways (100 KB, 4 MB, 5 MB)

and the obligations and proofs, the C build (also under ASan/UBSan) against the wasm, a
Clever program using the package, and that dist/ regenerates byte for byte.
docs/COMPILER_ISSUES.md lists the compiler gaps worked around.
