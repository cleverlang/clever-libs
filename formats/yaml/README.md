# clever-yaml

Convert UTF-8 YAML to JSON, validate a stream without emitting it, or turn JSON back into YAML. The loader follows js-yaml’s default schema, with block and flow collections, quoted and multiline scalars, tags, anchors, aliases and merge keys.

The [implementation](src/yaml.clvr) is pure CleverLang targeting **0.5** (`feat/05-monorepo-ir` pre-release): **0 C sources and 0 `unsafe` in `src/`**. Exports use `@noabort(strict)` and caller-owned buffers. The [C header](include/clever_yaml.h), the [JavaScript wrapper](js/clever_yaml.mjs) and locally built C and Wasm (`tools/dist.sh`, in `out/dist/`) are optional.

## Convert YAML to JSON

Create a `demo/` directory next to `clever-yaml/`. In `demo/clever.toml`:

```toml
[package]
name = "demo"

[deps]
yaml = { path = "../clever-yaml" }
```

In `demo/main.clvr`:

```clever
package demo
import yaml.*

fun main(io: Io): U8 {
  val (out, err, inp, fs, clock, rng, net, args) = io
  val src = b"service: api\nports: [80, 443]\n"
  var ws = Buf<U64>.zeros(clever_yaml_ws_size(src.len))
  var sb = Bytes.zeros(clever_yaml_sb_size(src.len))
  var dst = Bytes.zeros(128u64)
  val n = clever_yaml_to_json(src, ws, sb, dst, 0u64, 0u64)
  if (clever_yaml_is_error(n)) { return 1u8 }
  out.println(dst.sub(0u64, n))
  0u8
}
```

From `demo/` on Apple Silicon macOS:

```sh
clever check main.clvr
clever c main.clvr --exe --llvm --cleverlibc --platform darwin-arm64 -o demo
./demo
```

Output: `{"service":"api","ports":[80,443]}`. The last two arguments select compact JSON and the default expansion limit.

## Buffers, limits and errors

- `clever_yaml_ws_size` counts `U64` words. The string buffer and destination are measured in bytes. If the output is short, `clever_yaml_needed(ws)` gives the required size. Scratch buffers may also need to grow.
- `clever_yaml_load` returns the document count or an error. Use `clever_yaml_emit_json` to write the loaded tree. The low four flag bits select indentation, capped at 10 spaces. Set bit `16` to emit all documents as one array. For the reverse direction use `clever_yaml_json_to_yaml`.
- A nonzero limit caps the values emitted, including expanded aliases. The default is `16 × nodes + 1,048,576`. The [writer](src/json.clvr) rejects cycles and bounds its own stack separately from the [parser’s frame stack](src/machine.clvr). Validating a document alone does not guarantee it can be expanded to JSON.
- Use `clever_yaml_error_code` to distinguish [errors](src/base.clvr). Parser marks use zero-based lines and UTF-16 columns. Unlike a JavaScript string API, the byte API rejects invalid UTF-8. Timestamp keys use UTC, and single-document mode rejects empty streams.

## Verification

**24 kernel-proven bit-vector laws**, with no failed proofs or vacuous guards. [The suite](src/laws.clvr) checks frame and scan bounds, quote and escape handling, surrogate encoding, anchor isolation and the alias expansion budget. These are local invariants, not a proof of equivalence to js-yaml. The two integer-to-double comparisons are [tested, not proven](tests/tested_laws.txt).

From the repository root, with `clever` and `lean` on `PATH`:

```sh
clever check src/yaml.clvr
proofs=$(mktemp -d)
clever prove src/laws.clvr -o "$proofs/laws.json"
clever laws src/laws.clvr --vacuity -n 32
clever test src/laws.clvr --law u53_bits --n 32 --seed 1
clever test src/laws.clvr --law u53_bits_small --n 32 --seed 1
```

See [the native file converter](tests/native/main.clvr) and [the differential and YAML suite harness](tests/run.sh).

## Performance

The [recorded Node benchmark](BENCHMARKS.md) converted the 100.1 KB YAML input to JSON in **0.61 ms** with LLVM Wasm, **1.09 ms** with direct Wasm and **2.10 ms** with js-yaml. These are string-to-string medians, not native 0.5 timings.

## License

[Apache License 2.0 with LLVM Exceptions](LICENSE) (`Apache-2.0 WITH LLVM-exception`).
