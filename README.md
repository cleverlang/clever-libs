# clever-markdown

CommonMark 0.31.2 and the GitHub Flavored Markdown extensions to HTML, in pure CleverLang.
Built to replace marked in clevertools (Markdown preview, Markdown to HTML, input for the
Markdown to PDF layout).

- **CommonMark exact**: on all 652 examples of the CommonMark 0.31.2 spec, the output is byte
  for byte commonmark.js 0.31.2's (and the spec's). Differential fuzzing against commonmark.js
  finds no difference (tests/js/fuzz.mjs).
- **GFM**: tables (with alignment), strikethrough (`~x~`, `~~x~~`), task list items, extended
  autolinks (`www.`, `http(s)://`, `ftp://`, emails) and the tag filter, following
  cmark-gfm: 24 of 24 extension examples of the GFM spec. All 672 GFM spec examples are run
  in GFM mode too. The 19 that differ are listed in tests/gfm-known-diffs.txt: the spec runs
  its CommonMark examples with the extensions off, and CommonMark changed between 0.29 and
  0.31.
- **Safe mode**: raw HTML (block and inline) is escaped as text. `javascript:`, `vbscript:`,
  `file:` and `data:` links lose their `href`, and such images get `src=""`. `data:image/png`,
  `gif`, `jpeg` and `webp` stay allowed (commonmark.js's rule).
- **Outline**: the headings (level and plain text), for a table of contents.
- **Linear time** on cmark's pathological inputs: nested emphasis, brackets, backticks, deep
  lists and block quotes, unclosed links and comments, reference floods
  (tests/js/pathological.mjs).
- **No hidden allocation**: the caller provides the output, an arena and a workspace. Every
  export is `@noabort(strict)`, with no `unsafe` and no trap site left in the C or wasm
  builds.
- About **5x to 7x faster than marked** on the same input, measured in Node from string to
  string (BENCHMARKS.md).

## JavaScript

```js
import { loadMarkdown } from "./dist/clever-markdown.mjs";
const md = await loadMarkdown(await (await fetch("clever_markdown.simd.wasm")).arrayBuffer());
md.toHtml("# Hello *world*", { gfm: true });      // "<h1>Hello <em>world</em></h1>\n"
md.toHtml(untrusted, { gfm: true, safe: true });  // raw HTML escaped, unsafe URLs removed
md.outline("# A\n\n## B `c`");                     // [{ level: 1, text: "A" }, { level: 2, text: "B c" }]
```

Options: `gfm` (the extensions), `safe`, `breaks` (soft line breaks as `<br />`). The wrapper
grows the buffers in the module's memory as needed and keeps them between calls.

To drop it in for marked in clevertools, `marked.parse(text)` (GFM on by default) becomes
`md.toHtml(text, { gfm: true })`. The HTML follows CommonMark's reference renderer, so it
differs from marked's in the details that marked handles differently: whitespace between
tags, `<input disabled="" type="checkbox">`, nested emphasis edge cases, and the like.

## C ABI (dist/clever_markdown.h)

```c
uint64_t clever_md_ws_size(uint64_t n);      // workspace words (U32) suggested for n input bytes
uint64_t clever_md_arena_size(uint64_t n);   // arena bytes suggested for n input bytes
uint64_t clever_md_to_html(const uint8_t *src, uint64_t src_len, uint8_t *out, uint64_t out_len,
                           uint8_t *arena, uint64_t arena_len, uint32_t *ws, uint64_t ws_len,
                           uint32_t flags);   // HTML length, or an error
uint64_t clever_md_outline(...same...);       // "LEVEL\tTEXT\n" per heading, or an error
bool     clever_md_is_error(uint64_t r);
uint64_t clever_md_error_code(uint64_t r);    // 1 ERR_OUT, 2 ERR_WS, 3 ERR_ARENA, 4 ERR_INPUT
uint64_t clever_md_needed(const uint32_t *ws, uint64_t ws_len);   // after ERR_OUT: bytes needed
```

Flags: 1 GFM, 2 safe, 4 hard breaks. Input is UTF-8 and must be below 2^31 bytes. NUL becomes
U+FFFD. Invalid UTF-8 passes through unchanged. On ERR_OUT the output was rendered to the
end, and `clever_md_needed` gives the exact size: retry with that. On ERR_WS or ERR_ARENA,
retry with a larger buffer (the size hints are generous for ordinary documents, while
reference-heavy or deeply nested input can need more). An error never leaves a write
outside the given buffers. The outline's text is plain UTF-8 (entities decoded, markup
dropped, no HTML escaping). Escape it before you put it in HTML.

## Layout

| file | |
|---|---|
| src/api.clvr | the exports |
| src/blocks.clvr | the block parser (commonmark.js blocks.js), task items, the table hooks |
| src/inlines.clvr | the inline parser: a token list, delimiter and bracket stacks (inlines.js) |
| src/refs.clvr | link reference definitions: label normalization (Unicode case fold), hash table |
| src/render.clvr | the HTML renderer (render/html.js), URL normalization (mdurl), safe mode |
| src/gfm.clvr | GFM tables and extended autolinks (cmark-gfm semantics) |
| src/html.clvr | HTML block starts and ends, the tag filter |
| src/chars.clvr | character classes, UTF-8, the JavaScript whitespace and punctuation tests |
| src/layout.clvr | workspace layout, node and state fields, errors |
| src/tables.clvr, src/lits.clvr | generated: Unicode punctuation, case folding, HTML5 entities; output literals |
| src/laws.clvr | laws (errors, size hints, character tables, table sortedness for the binary searches) |
| js/clever-markdown.mjs | the JavaScript wrapper |

docs/DESIGN.md describes the design, where it deviates from commonmark.js, and why.

## Tests

`tests/run.sh` is the gate. It covers obligations and proofs, both wasm builds, the CommonMark
spec against commonmark.js, the GFM spec, differential fuzzing, safe mode, pathological
inputs, the buffer contract, native C under ASan/UBSan, and a check that dist/ is current.
See the header of tests/run.sh. `tools/dist.sh` regenerates dist/. The gate takes the host lock
for its proofs and timing steps; to hold it for the whole run:
`$CLEVERLANG/tools/heavy.sh bash -c 'cd /path/to/clever-markdown && IN_HEAVY=1 tests/run.sh'`.

Reference: commonmark@0.31.2 and commonmark-spec@0.31.2 from npm (in
`$RIVALS`, default /Users/betterclever/projects/clever/bench-clevertools/rivals/node_modules).
