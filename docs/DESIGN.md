# Design

## A port of commonmark.js, not a reinvention

The goal is HTML that is byte for byte that of commonmark.js 0.31.2, the CommonMark
reference implementation in JavaScript. The block parser (blocks.js), inline parser
(inlines.js) and renderer (render/html.js) are ported function by function, including the
behaviours that come from JavaScript:

- emphasis flanking looks at UTF-16 code units: a character outside the BMP next to a
  delimiter counts as neither whitespace nor punctuation;
- `trim()` and `\s` mean JavaScript's Unicode whitespace; punctuation is `[\p{P}\p{S}]`;
  link labels are case folded the way `toLowerCase().toUpperCase()` does it (the tables in
  src/tables.clvr are generated from the JavaScript engine by tools/gen_tables.mjs);
- entities are those of `entities` 3.0.1's `decodeHTMLStrict`, numeric references with the
  Windows-1252 mapping for 0x80-0x9F;
- URLs are normalized like mdurl 1.0.1 `encode`, and the safe-mode test is commonmark.js's
  regular expression (applied to the normalized URL);
- `cr()` uses the "last output was a newline" rule, and inside an image's alt text tags are
  disabled, as in the reference renderer.

## Memory

Two caller buffers. The workspace (`U32` words) holds the state header, the block nodes (18
words each, growing up), the reference records (8 words each, growing down from the end),
the reference hash table, and the per-paragraph inline scratch (tokens, delimiter and bracket
records). The arena (bytes) holds the leaf blocks' text (with container prefixes removed and
tabs expanded as commonmark.js does), per-paragraph scratch (decoded link destinations,
table cells), and the normalized reference labels (top down). Nothing is allocated. When a
buffer is short, parsing stops with ERR_WS or ERR_ARENA. When the output is short, rendering
continues, counting without writing, so that the caller learns the exact size it needs.

The inline phase does not build a tree. Each paragraph or heading is parsed into a flat
linked list of tokens (text ranges, code, breaks, open and close markers for emphasis,
links, images and strikethrough, autolinks, raw HTML) and rendered from it at once, so the
inline scratch is reused per paragraph.

## Linear time

- Blank lines skip the open containers that a blank line continues in O(1): each node
  records the depth of the deepest ancestor that a blank line would close, and the deepest
  list item.
- Backtick runs are indexed once per paragraph (by length, with a cursor per length), so code
  span matching is linear in total.
- Inline HTML comments, processing instructions, CDATA and declarations remember where a
  search for their terminator already failed.
- Thematic break scans remember where one failed on the line (cmark's
  `thematic_break_kill_pos`). commonmark.js is quadratic on `- - - … x`.
- Emphasis: `openers_bottom` is compared by position, not identity. commonmark.js compares the
  delimiter object, which may already be removed, and then scans to the bottom (cmark issue
  #389, quadratic in commonmark.js).
- Links: brackets carry sequence numbers, so deactivating the earlier `[` openers after a link
  is O(1), and link label scanning stops at 999 characters as the spec says.

## Deviations from commonmark.js

- **Link destinations nest parentheses at most 32 deep** (cmark's limit). commonmark.js has no
  limit, and the spec allows implementations to set one. A deeper destination is not a link.
- **Safe mode escapes raw HTML** as text (the task asked for escaping). commonmark.js replaces
  it with `<!-- raw HTML omitted -->`. Unsafe URLs are handled the same way as commonmark.js
  (links lose `href`, images get `src=""`).
- **Input is bytes**, not a JavaScript string: invalid UTF-8 passes through unchanged. NUL
  becomes U+FFFD as in commonmark.js.

## GFM

The extensions follow cmark-gfm (the GFM spec's implementation):

- tables: the delimiter row must have as many cells as the header (the paragraph's last line);
  rows continue until a blank line or the start of another block; `\|` inside cells; cells
  missing from a row are filled and extra ones dropped;
- strikethrough: one or two tildes, opener and closer of equal length, three or more are text;
- task list items: `[ ]`/`[x]`/`[X]` at the start of a list item's first paragraph;
- extended autolinks run after emphasis over runs of text outside links, with cmark-gfm's
  domain validation and trailing-punctuation and parenthesis trimming. cmark-gfm matches `www.`
  and `scheme://` while it parses inlines, and emails on consolidated text nodes afterwards.
  Treating all three as one post-pass can differ from it around backslash escapes and
  entities inside a would-be link;
- the tag filter escapes `<title>`, `<textarea>`, `<style>`, `<xmp>`, `<iframe>`,
  `<noembed>`, `<noframes>`, `<script>` and `<plaintext>` in raw HTML.

No cmark-gfm binary was available to fuzz against. GFM correctness rests on the GFM spec's
examples (all 672 run in GFM mode), on fuzzing that checks GFM mode equals CommonMark mode
where no extension applies, and on targeted regression tests.
