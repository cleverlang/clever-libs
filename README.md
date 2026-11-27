# clever-http

HTTP/1.1 message heads, chunked bodies and HPACK in [Clever](../cleverlang): a strict RFC
9110 / 9112 parser for requests and responses with the framing rules that stop request
smuggling, a streaming chunked transfer-coding decoder, and an RFC 7541 HPACK encoder and
decoder (static table, dynamic table, Huffman). No `unsafe`, no allocation, no trap site.
It compiles to one C file with a plain C ABI (`clever c`) and to WebAssembly (`clever wasm
--direct`, Clever's verified emitter, or through LLVM).

- **Strict where requests get smuggled.** CRLF only; obs-fold, whitespace before a colon,
  control characters in values, `Content-Length` with `Transfer-Encoding`, differing
  `Content-Length` lines, a `Content-Length` that is not plain digits, `Transfer-Encoding`
  in HTTP/1.0, a request whose last coding is not `chunked`, a coding list with an empty
  element or a parameter, `chunked` twice, a missing or duplicated `Host`, a chunk-size
  over 16 digits or 2^63, chunk extensions outside their grammar (bare CR or LF in a
  quoted string included): every one is an error, with a code that says which rule
  (docs/DESIGN.md §2, §3, §6). The HPACK decoder can also apply RFC 9113 §8.2.1 and §8.2.2,
  so that an HTTP/2 request does not smuggle CR, LF or `Transfer-Encoding` into HTTP/1.1.
- **Total on untrusted input.** Every export is `@noabort(strict)`: on every build the
  compiler checks that no bounds, overflow, shift, division or unwrap trap site is left,
  and that no export allocates, recurses or calls the host. `tools/sites.py` finds no trap
  site anywhere in the package, on C or on wasm. All memory is the caller's: the input,
  the output arrays, the chunked state (8 words) and the HPACK context.
- **SIMD where it pays, and off the critical path where it does not.** Field names are
  scanned 16 bytes at a time through two `lookup16` nibble tables (tchar), values and
  request-targets by lanewise comparisons; each mask is packed four bits per lane (one
  `SHRN` on NEON), and `ctz` finds the stop. A field line's value is scanned from the
  line's start, beside the name scan, so one scan per line is on the critical path
  (docs/DESIGN.md §7).
  The last bytes of a buffer take one overlapping load (a byte loop only for a buffer
  shorter than 16 bytes).
- **Proven.** 96 laws are proven by the Clever kernel, with no `sorry`. They cover: the
  character classes, nibble tables and Host table against their RFC definitions; case
  folding; the word constants of the names and fast paths; the Content-Length and
  chunk-size bounds; the chunk-extension DFA against the RFC 9112 grammar's state
  function, for every state and byte; the HPACK integers for every prefix HPACK uses and
  every encoded length; the static-table lookup. Of the Huffman code: canonical, complete, pairwise prefix-free,
  EOS, every one of the 4096 entries of the two-symbol decode table, and the canonical
  slow path. Seven more laws are property-tested: the vector forms, and one composition
  the bit-blaster cannot hold (tests/tested_laws.txt).
- **Tested against the references.** 180 hand-written head cases and 50 chunked bodies
  (every one also split at every offset); RFC 7541 Appendix C decoded, *encoded byte for
  byte*, and cross-checked with nghttp2 both ways; differential fuzzing under ASan/UBSan
  against picohttpparser, llhttp, httparse, nghttp2 and h2, every fuzzed head also replayed
  against a byte-at-a-time model of the grammar (tests/model.py); both wasm routes agree
  with native on every input. The last `tests/run.sh --full`: 300,000 heads (and the
  model on every one), 300,000 chunked bodies, 30,000 HPACK connections (135,437 blocks,
  70,352 of them also through h2, and their mutated blocks), 200,000 wasm inputs; no
  disagreement, no sanitizer report.
- **Speed.** Against picohttpparser, llhttp 9.4.4 and httparse 1.10.1 for HTTP/1.1, and
  nghttp2 1.71.0 and h2 0.4.20 for HPACK, all built `-O3 -mcpu=native` on an M5 Max:
  BENCHMARKS.md has every row; the summary is below.

## Use from C

Copy `dist/clever_http.c` and `dist/clever_http.h`: one translation unit, no dependencies.
`dist/clever_http.h` ends with the layouts (`CLEVER_HTTP_I_*`, `clever_http_field`, the
flags and the error codes).

```c
#include "clever_http.h"

uint64_t info[CLEVER_HTTP_INFO_WORDS];
clever_http_field f[64];
uint64_t r = clever_http_parse_request(buf, len, info, CLEVER_HTTP_INFO_WORDS, (uint32_t *)f, 4 * 64);
if (r == CLEVER_HTTP_INCOMPLETE) { /* read more, call again with the whole buffer */ }
else if (clever_http_is_error(r)) { /* 400: clever_http_error_code(r) says which rule */ }
else {
  /* the head is buf[0 .. r); the method is buf + info[CLEVER_HTTP_I_METHOD_OFF], ...;
     field i is buf + f[i].name_off (f[i].name_len), buf + f[i].value_off (f[i].value_len) */
  if (info[CLEVER_HTTP_I_FRAMING] == CLEVER_HTTP_F_CHUNKED) { /* chunked body follows */ }
  else { /* info[CLEVER_HTTP_I_CLEN] body bytes follow */ }
  int keep = info[CLEVER_HTTP_I_FLAGS] & CLEVER_HTTP_FL_KEEP_ALIVE;
}
```

```c
uint64_t st[8];
clever_http_chunked_init(st, 8);
for (;;) {                                      /* as bytes arrive: */
  uint64_t used = clever_http_chunked_decode(st, 8, in, n, out, n);   /* out: n bytes room */
  if (clever_http_is_error(used)) break;        /* 400 */
  consume(out, st[CLEVER_HTTP_CH_OUT]);
  if (st[CLEVER_HTTP_CH_DONE]) { /* in + used starts the next message */ break; }
}
```

```c
uint64_t cn = clever_hpack_ctx_size(4096);      /* one context per direction per connection */
uint8_t *dec = malloc(cn), *enc = malloc(cn);
clever_hpack_init(dec, cn, 4096);
clever_hpack_init(enc, cn, 4096);
uint64_t nf = clever_hpack_decode(dec, cn, block, blen, names_values, cap, (uint32_t *)f, 4 * 64,
                                  CLEVER_HPACK_VALIDATE);           /* fields, spans into names_values */
uint64_t bl = clever_hpack_encode(enc, cn, src, slen, (uint32_t *)f, 4 * nf, nf, out, outcap, 0);
```

| function | what |
|---|---|
| `clever_http_parse_request(buf, len, info, 16, hdrs, 4 * max)` | a request head: its length, `INCOMPLETE`, or an error |
| `clever_http_parse_response(...)` | a response head (the status code in `info[11]`, the reason in `info[3..4]`) |
| `clever_http_parse_headers(...)` | a field section alone (e.g. trailers) |
| `clever_http_chunked_init(st, 8)`, `clever_http_chunked_decode(st, 8, src, n, dst, cap)` | a chunked body as a stream: the bytes of `src` used; `st[2]` written, `st[3]` done |
| `clever_hpack_ctx_size(max)`, `clever_hpack_init(ctx, n, max)` | an HPACK context (tables up to 1 MiB) |
| `clever_hpack_decode(ctx, n, blk, bn, out, cap, hdrs, 4 * max, flags)` | one header block: the number of fields; bit 31 of a name length marks a never-indexed field |
| `clever_hpack_encode(ctx, n, src, sn, hdrs, 4 * count, count, out, cap, flags)` | one header block: its length (flags: Huffman and indexing policy; default nghttp2's) |
| `clever_hpack_decoder_set_max`, `clever_hpack_encoder_set_max` | SETTINGS_HEADER_TABLE_SIZE changes (size updates, RFC 7541 §4.2) |
| `clever_hpack_table_size`, `clever_hpack_table_count` | the dynamic table's size and entries |
| `clever_http_is_error(r)`, `clever_http_is_incomplete(r)`, `clever_http_error_code(r)` | results |

docs/DESIGN.md §1 describes every word of `info`, the flags and the results.

## Use from WebAssembly

`dist/clever_http.wasm` (`clever wasm --direct`, no imports) exports the same functions
and its memory; a `&Bytes` or a slice parameter is an (i32 pointer, i64 length) pair into
that memory above `__heap_base`, a `U64` an i64. `tests/wasm/wcheck.mjs` and
`bench/wasm/bench.mjs` show the calls.

## Layout

| path | what |
|---|---|
| `src/chars.clvr` | results, error codes, the vector scanners (`nibbles`, `scan`) |
| `src/h1.clvr` | request-line, status-line, field lines, framing and the smuggling rules |
| `src/chunked.clvr` | the streaming chunked decoder and its fast path |
| `src/hpack.clvr`, `src/hpack_dec.clvr`, `src/hpack_enc.clvr` | integers, the tables and the context; the decoder; the encoder |
| `src/huffman.clvr` | Huffman decoding (two symbols per 12-bit lookup) and encoding |
| `src/tables.clvr`, `src/huff_tables.clvr` | generated from RFC 7541's text and the RFCs' grammars (`tools/gen_tables.py`) |
| `src/laws.clvr`, `src/huff_laws.clvr` | the laws |
| `src/api.clvr`, `src/abi.h` | the exports; the layouts appended to the header |
| `tests/` | the gate (`tests/run.sh`), the cases, the C checkers and fuzzer, the model, the wasm checker |
| `bench/` | the corpus, the C, Rust and wasm harnesses, `run.sh`, `report.py`; `bench/results/` the raw logs |
| `tools/` | `clever.sh` (which compiler), `heavy.sh` (the host lock), `prove.sh`, `sites.py` (trap sites), `dist.sh`, `gen_tables.py`, `fetch_rfc.sh`, `fetch_refs.sh` |
| `dist/` | the drop-in files (regenerated by `tools/dist.sh`, checked by the gate) |

## Build

```sh
tools/clever.sh c src/api.clvr --require-noabort -o clever_http.c   # C
tools/clever.sh wasm src/api.clvr --direct -o clever_http.wasm       # Wasm 2.0, direct emitter
tools/dist.sh                                                       # dist/: C, header, wasm
```

`tools/clever.sh` runs `$CLEVER_BIN` if set, else `clever` on `PATH`, else
`../cleverlang/.lake/build/bin/clever`. Everything is built with `CLEVER_TV=strict`
(translation validation of every optimized function; a rejection is an error).

## Tests

`tests/run.sh` (a few minutes once proofs are cached; `--full`: the long runs) needs
clang, node, python3, cargo and Homebrew's libnghttp2; `tools/fetch_refs.sh` fetches
picohttpparser and llhttp at pinned versions and checksums. Expected outputs never come
from the code under test.

1. **Obligations.** Every law proven by the kernel or listed as tested and passing
   `clever test`; the exports' `@noabort` obligations exactly `tests/noabort.expect`;
   `--require-noabort`; no trap site on C or wasm; no `unsafe`.
2. **Tables** regenerate from RFC 7541's text; the Appendix C vectors re-extract.
3. **RFC 7541 Appendix C** under ASan/UBSan: every block decodes to the RFC's list and table
   size, every list encodes to the RFC's bytes, nghttp2 agrees both ways.
4. **Cases** under ASan/UBSan: tests/cases/h1.txt (RFC 9112 heads and smuggling vectors,
   every proper prefix INCOMPLETE or the same error) and tests/cases/chunked.txt (each body
   in one call, split at every offset, and byte by byte).
5. **Differential fuzzing** under ASan/UBSan. Heads go against picohttpparser, httparse
   and llhttp. Whenever Clever accepts, each must accept with the same spans (llhttp also
   with the same framing and keep-alive), and every head is replayed against
   tests/model.py. Chunked bodies go against picohttpparser, llhttp and httparse:
   whenever two finish, the same bytes and the same end. HPACK goes against nghttp2 and h2.
   `--full`: 300,000 heads, 300,000 bodies, 30,000 HPACK connections.
6. **Wasm**: the LLVM route and `--direct` give native Clever's result bytes on every
   input (200,000 with `--full`), under `node --no-maglev`.
7. **dist/** regenerates byte for byte and compiles with `-Wall -Wextra -Werror`.

## Responsible disclosure

If differential fuzzing finds an input on which a reference (picohttpparser, llhttp,
httparse, nghttp2, h2) crashes, or frames a message differently from what the RFCs allow,
the input is never committed. It is kept outside the repository (a private directory,
mode 700) and reported to the project concerned first. The gate stops when a reference
crashes (`reference-crash.bin`).

## Benchmarks

Against picohttpparser, llhttp 9.4.4 and httparse 1.10.1 (HTTP/1.1), nghttp2 1.71.0 and
h2 0.4.20 (HPACK), all from source with `-O3 -mcpu=native` / `target-cpu=native`, in one
process, on an M5 Max. BENCHMARKS.md has every row, the method, the raw logs and Round 1
against Round 2; it uses 15 paired rounds, and a win or a loss means more than 5%.

- **Heads**: ahead of llhttp on every head (2.5 to 3.4), and of picohttpparser and httparse
  on every head but one tie: the 37-byte GET against picohttpparser (1.00). 1.4 to 2.2 times
  picohttpparser's speed and 1.5 to 2.0 times httparse's on the others, while Clever also
  checks the framing. The browser GET parses at 8.7 GB/s and the POST to a JSON API at 11.1.
- **Chunked bodies**: ahead of all three with 32- and 256-byte chunks (1.23 to 1.80);
  ahead of picohttpparser and llhttp and level with httparse at 4 KiB; level with llhttp
  and httparse at 16 KiB (picohttpparser decodes in place and is about half as fast). Every
  extension is checked against the grammar.
- **HPACK**: decoding 1.49 to 1.91 times nghttp2's and h2's speed. Encoding gives
  nghttp2's block sizes byte count for byte count, 1.16 times nghttp2's speed on responses
  and level (0.97) on requests, and 1.37 to 1.81 times h2's.
- In all, over 44 rows: **39 wins, 5 ties, 0 losses** (Round 1: 30, 8, 6). Per reference:

  | against | wins | ties | losses |
  |---|---|---|---|
  | picohttpparser | 11 | 1 | 0 |
  | httparse | 10 | 2 | 0 |
  | llhttp | 11 | 1 | 0 |
  | nghttp2 | 3 | 1 | 0 |
  | h2 | 4 | 0 | 0 |

- **WebAssembly**: Clever's `--direct` emitter is 2.0 to 4.6 times faster than the LLVM
  route on every head, but 3.8 to 4.0 times slower on small-chunk bodies, and 1.2 to 1.5
  times slower on HPACK (it scalarizes the vector copies and compares).

`bench/run.sh` reproduces the run under the host lock; `bench/report.py` makes the tables
and `bench/compare.py` compares two rounds.
