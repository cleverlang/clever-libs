# clever-markdown

Render CommonMark to HTML or extract a plain-text heading outline. Enable GitHub Flavored Markdown for tables, task lists, strikethrough, extended autolinks and tag filtering.

The parser and renderer are pure CleverLang, targeting **0.5** (`feat/05-monorepo-ir` pre-release): **0 C sources and 0 `unsafe` in `src/`**. The [API](src/api.clvr) uses caller-owned buffers and `@noabort(strict)`. The [C header](include/clever_markdown.h), locally built C and WebAssembly (`tools/dist.sh`, in `out/dist/`) and the [JavaScript wrapper](js/clever-markdown.mjs) are separate from the native path.

## Render a heading

Create a `demo/` directory next to `clever-markdown/`. In `demo/clever.toml`:

```toml
[package]
name = "demo"

[deps]
markdown = { path = "../clever-markdown" }
```

In `demo/main.clvr`:

```clever
package demo
import markdown.*

fun main(io: Io): U8 {
  val (out, err, inp, fs, clock, rng, net, args) = io
  val src = b"# Tea & coffee\n"
  var ws = Buf<U32>.zeros(clever_md_ws_size(src.len))
  var arena = Bytes.zeros(clever_md_arena_size(src.len))
  var dst = Bytes.zeros(128u64)
  val n = clever_md_to_html(src, dst, arena, ws, 2u32)
  if (clever_md_is_error(n)) { return 1u8 }
  out.write(dst.sub(0u64, n))
  0u8
}
```

From `demo/` on Apple Silicon macOS:

```sh
clever check main.clvr
clever c main.clvr --exe --llvm --cleverlibc --platform darwin-arm64 -o demo
./demo
```

Output: `<h1>Tea &amp; coffee</h1>` followed by a newline. The `2u32` flag enables safe mode.

## Rendering contract

- Combine flags with bitwise OR: `1` for GFM, `2` to escape raw HTML and filter URL schemes, `4` to render soft breaks as hard breaks. Raw HTML is enabled by default. Safe mode allows selected image data URLs; see [the renderer](src/render.clvr) for the exact policy.
- The workspace size is in `U32` words; arena and output sizes are bytes. The size helpers are hints. If `clever_md_is_error(n)` is true, inspect `clever_md_error_code(n)`. On `ERR_OUT`, retry with `clever_md_needed(ws)` output bytes. For `ERR_WS` or `ERR_ARENA`, grow that buffer.
- `clever_md_outline` takes the same arguments and emits `level`, a tab, heading text and a newline per heading. The text is **not** HTML-escaped.

## Verification

**26 kernel-proven laws: 22 bit-vector proofs and 4 finite data checks.** No failed proofs or vacuous guards. [The laws](src/laws.clvr) cover size hints, error codes, character classes, entity spellings, heading digits, link nesting and scanner progress. ATX headings outside levels 1–6 are rejected, not silently clamped. The progress laws bound individual scan steps, not the complexity of the whole parser.

From the repository root, with `clever` and `lean` on `PATH`:

```sh
clever check src/api.clvr
proofs=$(mktemp -d)
clever prove src/laws.clvr -o "$proofs/laws.json"
clever laws src/laws.clvr --vacuity -n 32
clever test src/laws.clvr --law entity_names_sorted --n 32 --seed 1
```

Entity-name ordering is [tested separately](tests/tested_laws.txt), not counted as proven. See [design notes](docs/DESIGN.md), [GFM differences](tests/gfm-known-diffs.txt) and the [compatibility tests](tests/run.sh).

## Performance

In the [recorded Node benchmark](BENCHMARKS.md), the 1 MB GFM input took **10.6 ms** with LLVM SIMD Wasm, **12.3 ms** with direct Wasm and **66.9 ms** with marked. These are string-to-string medians, not native 0.5 timings. The renderers differ in HTML formatting.

## License

[Apache License 2.0 with LLVM Exceptions](LICENSE) (`Apache-2.0 WITH LLVM-exception`).
