# Benchmarks

clever-yaml (dist/clever_yaml.wasm, the LLVM route, and dist/clever_yaml.direct.wasm, Clever's
own emitter) through its shipped JS wrapper dist/clever_yaml.mjs, against **js-yaml 4.1.0**
(what clevertools ships), in Node.

## Method

- Script: `bench-clevertools/bench-yaml.mjs` (`node bench-yaml.mjs`), run under the host lock
  (`tools/heavy.sh`), 2026-12-11. Node v24.14.1 (V8), Apple M5 Max, macOS 27.3.
- Timing: the shared harness's `race` (bench-clevertools/lib.mjs): 7 rounds, each function
  repeated for at least 150 ms (400 ms on the 5 MB document) per round, order rotated each
  round, after a warm-up call; the **median** ms per call is reported.
- Ratio = js-yaml time / clever-yaml time (> 1: clever-yaml is faster).
- Before timing, every output of every build is checked equal to js-yaml's, byte for byte
  (for `load`, `JSON.stringify` of the value; for `validate`, the verdict).
- What is timed is what a page does with each library, string in and string (or value) out:

| case | js-yaml | clever-yaml |
|---|---|---|
| yaml->json | `JSON.stringify(yaml.load(t), null, 2)` | `Y.toJson(t)` |
| load | `yaml.load(t)` | `Y.load(t)` (toJson with indent 0, then `JSON.parse`) |
| json->yaml | `yaml.dump(JSON.parse(j), {lineWidth: -1, noRefs: true})` | `Y.toYaml(j)` |
| dump | `yaml.dump(v, {lineWidth: -1, noRefs: true})` | `Y.dump(v)` (`JSON.stringify`, then toYaml) |
| validate | `try { yaml.load(t) }` | `Y.validate(t)` (the loader alone) |
| tidy | `yaml.dump(yaml.load(t), {lineWidth: -1, noRefs: true})` | `Y.tidy(t)` (toJson + toYaml in wasm memory) |

- Documents: config (1 KB), a hand-written service config (comments, anchors, aliases, merge
  keys, literal and folded block scalars, flow collections, quoted strings with escapes);
  small (2 KB), medium (100 KB) and large (5 MB): `yaml.dump` of the records of
  bench-clevertools/data/data.json (id, name, email, float score, tags list, boolean), records
  repeated with new ids past the file's end. The JSON inputs are `JSON.stringify(v, null, 2)`
  of the same data.

## Results

| case | document | input | js-yaml 4.1.0 | clever_yaml.wasm | clever_yaml.direct.wasm | ratio clever_yaml.wasm | ratio clever_yaml.direct.wasm |
|---|---|---:|---:|---:|---:|---:|---:|
| yaml->json | config (1 KB) | 1.0 KB | 0.02 ms | 0.01 ms | 0.01 ms | 2.54x | 1.50x |
| yaml->json | small (2 KB) | 2.1 KB | 0.04 ms | 0.01 ms | 0.02 ms | 3.28x | 1.81x |
| yaml->json | medium (100 KB) | 100.1 KB | 2.10 ms | 0.61 ms | 1.09 ms | 3.46x | 1.92x |
| yaml->json | large (5 MB) | 5120.1 KB | 98.9 ms | 29.3 ms | 52.4 ms | 3.37x | 1.89x |
| load | config (1 KB) | 1.0 KB | 0.01 ms | 0.01 ms | 0.02 ms | 1.44x | 0.97x |
| load | small (2 KB) | 2.1 KB | 0.04 ms | 0.02 ms | 0.03 ms | 2.29x | 1.39x |
| load | medium (100 KB) | 100.1 KB | 1.78 ms | 0.74 ms | 1.23 ms | 2.40x | 1.45x |
| load | large (5 MB) | 5120.1 KB | 89.0 ms | 38.0 ms | 61.0 ms | 2.34x | 1.46x |
| json->yaml | config (1 KB) | 2.1 KB | 0.03 ms | 0.01 ms | 0.01 ms | 3.85x | 2.50x |
| json->yaml | small (2 KB) | 3.0 KB | 0.05 ms | 0.01 ms | 0.02 ms | 4.40x | 2.60x |
| json->yaml | medium (100 KB) | 144.6 KB | 2.33 ms | 0.50 ms | 0.86 ms | 4.65x | 2.70x |
| json->yaml | large (5 MB) | 7304.3 KB | 132 ms | 25.0 ms | 42.9 ms | 5.25x | 3.06x |
| dump | config (1 KB) | 1.3 KB | 0.03 ms | 0.01 ms | 0.01 ms | 3.19x | 2.19x |
| dump | small (2 KB) | 2.0 KB | 0.05 ms | 0.01 ms | 0.02 ms | 3.40x | 2.21x |
| dump | medium (100 KB) | 96.2 KB | 2.20 ms | 0.64 ms | 0.97 ms | 3.45x | 2.26x |
| dump | large (5 MB) | 4930.2 KB | 125 ms | 30.6 ms | 47.5 ms | 4.08x | 2.63x |
| validate | config (1 KB) | 1.0 KB | 0.02 ms | 0.01 ms | 0.01 ms | 2.96x | 1.63x |
| validate | small (2 KB) | 2.1 KB | 0.04 ms | 0.01 ms | 0.02 ms | 3.91x | 1.99x |
| validate | medium (100 KB) | 100.1 KB | 1.79 ms | 0.44 ms | 0.87 ms | 4.07x | 2.06x |
| validate | large (5 MB) | 5120.1 KB | 88.2 ms | 21.7 ms | 42.5 ms | 4.06x | 2.07x |
| tidy | config (1 KB) | 1.0 KB | 0.05 ms | 0.01 ms | 0.02 ms | 3.57x | 2.06x |
| tidy | small (2 KB) | 2.1 KB | 0.08 ms | 0.02 ms | 0.04 ms | 3.72x | 2.08x |
| tidy | medium (100 KB) | 100.1 KB | 3.99 ms | 1.01 ms | 1.82 ms | 3.94x | 2.19x |
| tidy | large (5 MB) | 5120.1 KB | 218 ms | 50.5 ms | 91.5 ms | 4.32x | 2.38x |

## Wins

- **YAML -> JSON** (clevertools' converter): 3.3-3.5x from 2 KB to 5 MB.
- **JSON -> YAML**: 3.9-5.3x; **dump** of a JS value: 3.2-4.1x.
- **validate**: 3.9-4.1x from 2 KB up; **tidy** (YAML in, js-yaml-style YAML out): 3.6-4.3x.
- The ≥3x target holds on every case above except the ones below.

## Losses and misses (below the 3x target)

- **yaml->json on the 1 KB config: 2.5x; validate on it: 2.96x.** At ~10 µs per call the wrapper's fixed work (BigInt
  arguments, TextEncoder/TextDecoder calls) is a large share; the library's own rate on that
  document is the same as on large ones (natively 4.5 µs load + 1.5 µs JSON for 1 KB).
- **load (YAML to a JS value): 1.4x (1 KB) to 2.3-2.4x (2 KB - 5 MB).** clever-yaml produces
  JSON text in wasm and V8's `JSON.parse` builds the objects; on the 5 MB document that parse
  alone is about a third of the total (bench/phases.mjs), so beating js-yaml 3x here would
  need the wasm side ~1.7x faster than it is. Pages that only need JSON text, a verdict, or
  YAML out should call toJson / validate / tidy / toYaml, not load.
- **The direct wasm build** (Clever's own emitter, no LLVM) is 1.4-3.1x: faster than js-yaml
  everywhere except `load` on the 1 KB config (0.97x), but about 1.7x slower than the LLVM
  build. Ship the LLVM build.
- Build flags tried for the LLVM route (bench/variants.mjs, same harness): bulk memory +
  sign-ext + non-trapping float-to-int, `-mcpu=lime1`, `-O2`, `-mllvm -inline-threshold=400`:
  all within noise of the default `-O3 -msimd128` (bulk memory 2-8% slower on toYaml), so the
  default stays.

## Where the time goes (5 MB document, native C build, sampling profile)

Loading is ~75% of YAML -> JSON (14.6 ms load, 5.5 ms JSON natively). The time is spread over
the loader's state machine (its registers and frames live in the caller's workspace, so
every step is a bounds-checked load or store), the separator skip, plain-scalar reads,
implicit type resolution and duplicate-key checks; the writer's time is string escaping and
shortest-double printing. No single function is more than a quarter of the total.
