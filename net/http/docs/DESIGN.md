# clever-http: design

clever-http is an HTTP/1.1 message-head parser (RFC 9110, RFC 9112), a chunked
transfer-coding decoder (RFC 9112 §7.1), and an HPACK header-compression encoder and
decoder (RFC 7541), written in Clever. Every export is `@noabort(strict)`: on every
build the compiler checks that no bounds, overflow, shift, division or unwrap trap is
left, and that the export never allocates, recurses or calls the host. The package has
no `unsafe` code. Every buffer belongs to the caller: input bytes, output arrays and
workspaces are all passed in.

This document says what is accepted and what is rejected, why, and how. "Strict" means
the stricter of the choices RFC 9112 leaves open (MAY, SHOULD), picked so that two strict
recipients cannot frame one byte stream in two different ways. In one place it is
stricter than RFC 9110 allows: empty list elements in `Transfer-Encoding` (§3).

## 1. The C ABI

The compiler generates `out/dist/clever_http.c`, one translation unit with no dependencies,
and `include/clever_http.h`, the prototypes (`clever header`) followed by the layout
constants of `src/abi.h`. In C, a `&Bytes` parameter is a pointer and a length, and a
`&mut Slice<U32>` is a `uint32_t *` and a count.

### Results

Every parsing function returns a `uint64_t`:

| value | meaning |
|---|---|
| `r < 2^63` | success; the value depends on the function |
| `2^64 - 1` (`CLEVER_HTTP_INCOMPLETE`) | the input so far is valid, but more bytes are needed |
| `2^64 - code`, `2 <= code <= 255` | an error; `clever_http_error_code(r)` returns `code` (table in §6) |

The helper exports are `clever_http_is_error`, `clever_http_is_incomplete` and
`clever_http_error_code`.

### HTTP/1.1 heads

```c
uint64_t clever_http_parse_request(const uint8_t *buf, uint64_t len,
                                   uint64_t *info, uint64_t info_len,   /* >= 16 words */
                                   uint32_t *hdrs, uint64_t hdrs_len);  /* 4 words per header */
uint64_t clever_http_parse_response(...same...);
uint64_t clever_http_parse_headers(...same...);   /* a bare field section, e.g. trailers */
```

On success the result is the length of the head: the start line, the field lines, and
the empty line. The body (if any) starts at that offset. A call does not keep state. If
the result is `INCOMPLETE`, the caller reads more bytes and calls again with the whole
buffer, as with picohttpparser. `info` and `hdrs` are written on success; after
`INCOMPLETE` or an error their contents are unspecified.

`hdrs` holds 4 `uint32_t` per field line: name offset, name length, value offset, value
length. Offsets point into `buf`. The value has no leading or trailing whitespace.
Bit 31 of the name length is the HPACK "never indexed" flag. The HTTP/1 parser always
writes it as 0. The HPACK decoder sets it, and the encoder reads it (§4). `info` (word
indices are the `CLEVER_HTTP_I_*` constants):

| word | request | response |
|---|---|---|
| 0 | method id: 1 GET, 2 HEAD, 3 POST, 4 PUT, 5 DELETE, 6 CONNECT, 7 OPTIONS, 8 TRACE, 9 PATCH, 0 any other token | 0 |
| 1, 2 | method offset, length | 0 |
| 3, 4 | request-target offset, length | reason-phrase offset, length |
| 5 | minor version (0 or 1) | minor version |
| 6 | number of field lines | number of field lines |
| 7 | body framing: 0 `LENGTH` (word 8 bytes; 0 when there is no body), 1 `CHUNKED` | 0 `LENGTH`, 1 `CHUNKED`, 2 `UNTIL_CLOSE`, 3 `NONE` (1xx, 204, 304) |
| 8 | content length | content length |
| 9 | flags (below) | flags |
| 10 | index of the Host field line, or `2^64 - 1` | `2^64 - 1` |
| 11 | request-target form: 0 origin, 1 absolute, 2 authority, 3 asterisk | status code |
| 12..15 | 0 | 0 |

Flags: bit 0 keep-alive (the connection persists after this message: RFC 9112 §9.3),
bit 1 `Connection: close`, bit 2 `Connection: keep-alive`, bit 3 `Connection: upgrade`,
bit 4 an `Upgrade` field, bit 5 `Expect: 100-continue`, bit 6 a `Transfer-Encoding`
field, bit 7 a `Content-Length` field.

### Chunked bodies

```c
uint64_t clever_http_chunked_size(void);                       /* state words: 8 */
uint64_t clever_http_chunked_init(uint64_t *st, uint64_t st_len);
uint64_t clever_http_chunked_decode(uint64_t *st, uint64_t st_len,
                                    const uint8_t *src, uint64_t src_len,
                                    uint8_t *dst, uint64_t dst_len);
```

A decoder is a state of 8 words. Each call decodes the next bytes of the chunked body
from `src` and writes the chunk data to `dst`, which needs `src_len` bytes. It returns
the number of bytes of `src` it consumed. Word 2 of the state then holds the number of
bytes written to `dst`, and word 3 is 1 once the last chunk and the trailer section have
been read. When that happens, the bytes after the consumed ones belong to the next
message. The decoder streams: input may be split anywhere, even inside a chunk-size
line, an extension, a CRLF or a trailer field.

### HPACK

```c
uint64_t clever_hpack_ctx_size(uint64_t max_table);   /* bytes; 0 if max_table > 2^20 */
uint64_t clever_hpack_init(uint8_t *ctx, uint64_t ctx_len, uint64_t max_table);
uint64_t clever_hpack_decode(uint8_t *ctx, uint64_t ctx_len, const uint8_t *block, uint64_t n,
                             uint8_t *out, uint64_t out_len, uint32_t *hdrs, uint64_t hdrs_len,
                             uint64_t flags);   /* the number of fields */
uint64_t clever_hpack_encode(uint8_t *ctx, uint64_t ctx_len, const uint8_t *src, uint64_t src_len,
                             const uint32_t *hdrs, uint64_t hdrs_len, uint64_t count,
                             uint8_t *out, uint64_t out_len, uint64_t flags);  /* the block's length */
uint64_t clever_hpack_decoder_set_max(uint8_t *ctx, uint64_t ctx_len, uint64_t max_table);
uint64_t clever_hpack_encoder_set_max(uint8_t *ctx, uint64_t ctx_len, uint64_t max_table);
uint64_t clever_hpack_table_size(const uint8_t *ctx, uint64_t ctx_len);
uint64_t clever_hpack_table_count(const uint8_t *ctx, uint64_t ctx_len);
```

A context is one direction of one connection: one decoder or one encoder. Decoded names
and values are copied to `out`, and `hdrs` holds their spans (4 words per field, the
same layout as HTTP/1). The encoder reads its fields from `src` through the same kind
of spans. After an error, the context is unspecified. HPACK errors are connection
errors (RFC 9113 §4.3), so the connection is closed. `decoder_set_max` records a new
SETTINGS_HEADER_TABLE_SIZE (a smaller one than the table's makes the next block start
with a size update); `encoder_set_max` shrinks the table now and makes the next block
start with the size update(s) RFC 7541 §4.2 asks for (the smallest since the last block,
then the current one).

## 2. HTTP/1.1: what is accepted

The grammar is RFC 9112's, with these choices:

| rule | choice | RFC |
|---|---|---|
| line endings | exactly CRLF; a bare LF or a bare CR is an error | 9112 §2.2 allows a bare LF (MAY) |
| empty lines before the request-line | skipped (CRLF only) | 9112 §2.2 SHOULD |
| method | 1*tchar | 9110 §9 |
| separators in the request-line and status-line | exactly one SP | 9112 §3 (a recipient MAY accept other whitespace) |
| request-target | 1*VCHAR (0x21..0x7E); `*` only with OPTIONS; authority-form only with CONNECT (CONNECT needs it); otherwise it starts with `/` (origin-form) or is absolute-form (`scheme ":"`) | 9112 §3.2 |
| HTTP-version | exactly `HTTP/1.1` or `HTTP/1.0` | 9112 §2.3 |
| status-line | `HTTP/1.x SP 3DIGIT SP reason`; the second SP is required; status 100..599; reason is `*(HTAB / SP / VCHAR / obs-text)` | 9112 §4, 9110 §15 |
| field name | 1*tchar, then `:` with no whitespace before it | 9112 §5.1 MUST reject |
| field value | after the colon, OWS, then bytes in HTAB, SP, VCHAR and obs-text (0x80..0xFF), then OWS; NUL, other controls and DEL are errors | 9110 §5.5 (CR, LF, NUL MUST) and the strict choice for the other controls |
| obs-fold | an error, and so is whitespace at the start of the first field line | 9112 §5.2, §2.2 |
| field lines | at most `hdrs_len / 4` | |
| buffer | under 2^32 bytes (spans are 32-bit) | |

## 3. HTTP/1.1: framing and request smuggling

Request smuggling happens when two parties read one byte stream as different message
sequences. Each rule here removes one source of disagreement:

| case | request | response |
|---|---|---|
| `Content-Length` is not 1*DIGIT (empty, sign, space inside, a list `5, 5`, hex) | error | error |
| `Content-Length` of 9223372036854775800 or more (within 8 of 2^63) | error (proven bound, §5) | error |
| several `Content-Length` lines with different values | error | error |
| several with the same value | one value (9110 §8.6 allows this) | same |
| `Transfer-Encoding` and `Content-Length` together | error (9112 §6.1 MAY reject; strict) | error (9112 §6.3 "ought to be handled as an error") |
| `Transfer-Encoding` in an HTTP/1.0 message | error (9112 §6.1 MUST treat as faulty) | error |
| `Transfer-Encoding` coding list | tokens separated by exactly one comma with OWS around it, compared case-insensitively; an empty element (`,chunked`, `chunked,`, `gzip,,chunked`), a parameter (`;`), or a non-token is an error; `chunked` appears at most once (several field lines form one list) | same |
| `chunked` not the final coding | error (9112 §6.1 MUST respond 400) | `UNTIL_CLOSE` (9112 §6.3 rule 4) |
| `chunked` final | `CHUNKED` | `CHUNKED` |
| no `Transfer-Encoding`, no `Content-Length` | `LENGTH` 0 | `UNTIL_CLOSE` |
| status 1xx, 204 | | `NONE`; a `Content-Length` or `Transfer-Encoding` is an error (9110 §8.6, 9112 §6.1 MUST NOT send) |
| status 304 | | `NONE` |
| `Host` in an HTTP/1.1 request | exactly one line (9112 §3.2 MUST respond 400 otherwise); value is `uri-host [":" port]` characters (ALPHA DIGIT `-._~!$&'()*+,;=%:[]`), possibly empty | |

Empty list elements: RFC 9110 §5.6.1 asks a recipient to ignore a reasonable number of
them. For `Transfer-Encoding`, the field that decides where a message ends, this parser
rejects them instead: implementations handle such lists in different ways, and an error
is the one answer that cannot disagree with another reader about the framing.

Keep-alive (RFC 9112 §9.3): `close` wins over `keep-alive`; HTTP/1.1 persists unless
closed, HTTP/1.0 only with `keep-alive`; a response whose body ends with the connection
(`UNTIL_CLOSE`) never leaves a connection to keep.

Names are compared case-insensitively, by setting the 0x20 bit of each byte. A law
proves that this is exact for tchar bytes against the lowercase names that matter
(letters and `-`). The names compared (`host`, `content-length`, `transfer-encoding`,
`connection`, `expect`, `upgrade`) and the usual values (`chunked`, `keep-alive`,
`close`) are compared as 4- or 8-byte words, whose constants a law checks against the
bytes.

The smuggling vectors are cases of `tests/cases/h1.txt` and `tests/cases/chunked.txt`,
each with the error it must give: obs-fold, bare CR and LF, `Transfer-Encoding: chunked,
identity`, `xchunked`, `Transfer-Encoding : chunked`, a `\v` or `\f` before `chunked`,
`Content-Length: +5`, `5, 5`, two different `Content-Length` lines, CL with TE, TE in
HTTP/1.0, `chunked` twice, chunk-size overflow, chunk extensions outside their grammar.

## 4. HPACK (RFC 7541)

- **Integers** (§5.1): N-bit prefixes; a value needs at most 5 continuation bytes and
  must be under 2^32, otherwise `BAD_INTEGER`. Both directions are branch-free word
  functions (the 7-bit groups are or-ed, as they sit at disjoint bits). For the prefixes
  HPACK uses (4, 5, 6, 7), laws prove for every value below 2^32 and each encoded length
  K (1 to 6) that the encoder's word is the K-byte encoding the RFC prescribes and that
  the decoder reads it back as the value with length K.
- **Strings** (§5.2): the length must fit in the block, otherwise `TRUNCATED`. Huffman
  strings decode through a 4096-entry table indexed by the next 12 bits. Each entry
  holds up to two symbols and the bits they use. Codes longer than 12 bits fall back to
  canonical decoding with per-length limits. Padding longer than 7 bits, padding that is
  not all ones, and an explicit EOS are all `BAD_HUFFMAN`. The encoder writes Huffman
  when it is shorter (as nghttp2 and h2 do), 32 bits at a time.
- **Static table** (Appendix A): 61 entries, generated by `tools/gen_tables.py`. A
  collision-free hash of the name gives the encoder's static lookup.
- **Dynamic table** (§4): a ring of entry records and a ring of bytes, both inside the
  caller's context. An entry costs `name + value + 32`. Insertion evicts from the oldest
  end until the new entry fits; an entry larger than the table empties the table and is
  not inserted (§4.4). A size update must come before the first field of a block and
  must not exceed the protocol maximum (`BAD_SIZE_UPDATE`).
- **Encoder lookup**: a hash index of the dynamic table (twice as many slots as entry
  records), keyed by the name's hash and holding insertion numbers, probed linearly; the
  entry records keep the hashes of the name and of the name and value. Evicted entries
  are recognized by their insertion number and skipped; the index is rebuilt when half of
  its slots have been written. A long value's hash samples its length, first 16, middle 8
  and last 16 bytes: a collision costs one comparison, as every candidate is compared
  whole. Context initialization writes the header and clears the index only (records and
  bytes are read for live entries only, which insertion writes first).
- **Encoder policy** (`flags` bits 0-1: Huffman 0 shorter, 1 never, 2 always; bits 2-3:
  indexing 0 like nghttp2, 1 every field, 2 none): by default the encoder indexes like
  nghttp2's `hd_deflate_should_indexing`. It does not index `:path`, `age`,
  `content-length`, `etag`, `if-modified-since`, `if-none-match`, `location`,
  `set-cookie`, or entries above 3/4 of the table. `authorization`, and `cookie`
  values under 20 bytes, are never indexed. So compressed sizes can be compared with
  nghttp2's.
- **Decoder field validation** (`flags` bit 0, RFC 9113 §8.2.1): with this bit set,
  names must be lowercase tchar (a pseudo-header may start with `:`), and values must
  have no NUL, CR or LF and no leading or trailing SP or HTAB. These rules stop
  CRLF injection and header smuggling when HTTP/2 is translated to HTTP/1.1.

## 5. What is proven, what is tested

Proven by the Clever kernel (`clever prove`; `proof by bv` or `decide`; no `sorry`):

- the tchar nibble tables used by `lookup16` are the tchar set of RFC 9110 §5.6.2, for
  all 256 bytes; the field-value, request-target and Host character classes match
  their RFC definitions; case folding by `| 0x20` is exact for the names compared
- the decimal Content-Length and hexadecimal chunk-size accumulators never overflow
  under the guards the parser applies (Content-Length stays below 2^63; chunk-size, at
  most 16 digits, below 2^63), and the guards turn away only values within 8 of 2^63
  (Content-Length) or none below 2^63 (chunk-size)
- HPACK prefix integers: for each prefix size 4..7 and encoded length 1..6, the encoder
  gives the RFC's bytes and the decoder reads them back (48 laws; the composition of the
  two is property-tested, as the kernel's bit-blaster runs out of memory on it)
- the HPACK static lookup finds every entry of Appendix A, by name and by name and value
- the chunk-extension DFA equals the RFC 9112 §7.1.1 grammar's state function for every
  state and byte; the length mask and the word constants of the fast paths are the bytes
  and lengths they stand for; case folding is exact for any byte against a letter
- the Huffman code table is canonical for its lengths, complete (Kraft sum 1), and
  prefix-free (pairwise); EOS is 30 ones; every entry of the 12-bit decode table
  decodes the symbols whose codes it starts with; the slow path's limits are the
  canonical ones
- the error encoding round-trips, and no success value is an error

The vector forms of the character classes (`lookup16`, lanewise comparisons, the
`nibbles` mask) are not translated by the kernel. tools/gen_tables.py writes the vector
constants from the same numbers as the proven arrays (the gate checks the generated
files), and `clever test` checks the vector forms against the arrays on random bytes
(tests/tested_laws.txt).

Tested by `tests/run.sh`, against references that are not the code under test:
RFC 9112 cases and smuggling vectors with hand-written expectations, the RFC 7541
Appendix C vectors, differential fuzzing against picohttpparser, llhttp, httparse,
nghttp2 and h2 under ASan/UBSan, and both wasm routes against native.

## 6. Error codes

| code | name | |
|---|---|---|
| 1 | INCOMPLETE | more bytes needed |
| 2 | TOO_LARGE | input of 2^32 bytes or more |
| 3 | CAPACITY | an output array or workspace is too small |
| 4 | TOO_MANY_HEADERS | more field lines than `hdrs` holds |
| 5 | BAD_METHOD | |
| 6 | BAD_TARGET | |
| 7 | BAD_VERSION | |
| 8 | BARE_LF | LF not preceded by CR |
| 9 | BARE_CR | CR not followed by LF |
| 10 | BAD_HEADER_NAME | empty, not tchar, or whitespace before the colon |
| 11 | BAD_HEADER_VALUE | a control character other than HTAB, or DEL |
| 12 | OBS_FOLD | a field line that starts with SP or HTAB |
| 13 | BAD_CONTENT_LENGTH | |
| 14 | CONFLICTING_CONTENT_LENGTH | |
| 15 | CL_AND_TE | |
| 16 | BAD_TRANSFER_ENCODING | |
| 17 | CHUNKED_NOT_FINAL | request |
| 18 | TE_IN_HTTP10 | |
| 19 | MISSING_HOST | |
| 20 | DUPLICATE_HOST | |
| 21 | BAD_HOST | |
| 22 | BAD_STATUS | |
| 23 | BODY_FORBIDDEN | CL or TE in a 1xx or 204 response |
| 30 | BAD_CHUNK_SIZE | no hex digit |
| 31 | CHUNK_SIZE_OVERFLOW | more than 16 digits, or 2^63 or more |
| 32 | BAD_CHUNK_EXT | |
| 33 | BAD_CHUNK_END | chunk data not followed by CRLF |
| 34 | BAD_TRAILER | |
| 40 | HPACK_BAD_INDEX | |
| 41 | HPACK_BAD_INTEGER | |
| 42 | HPACK_TRUNCATED | |
| 43 | HPACK_BAD_HUFFMAN | |
| 44 | HPACK_BAD_SIZE_UPDATE | |
| 45 | HPACK_CAPACITY | `out` or `hdrs` too small |
| 46 | HPACK_BAD_FIELD | RFC 9113 §8.2.1 validation |
| 47 | HPACK_BAD_CTX | the context was not initialized for this size |

## 7. How the HTTP/1 scanners work

**One scan per field line on the critical path.** A field line costs a vector scan for the
name (tchar, by two `lookup16` nibble tables whose and is 0 exactly outside tchar) and one
for the value (a lane below 0x20 or 0x7F stops it). Each 16-byte comparison mask is packed
four bits per lane by a shift-right-narrow (`nibbles`: a 16-bit lane shift and an
even-byte shuffle, which LLVM emits as one `SHRN` on NEON), so the first stop is `ctz / 4`.
The value scan starts at the line's *start*, not after the colon. The name (tchar), the
colon and SP hold no byte the value scan stops at, so on the usual line the first stop
from the line start is the value's end (an HTAB in the OWS stops it earlier, and then the
value is scanned again from its start). So the position of the next line depends on that
one scan; the name scan, the colon and the OWS only feed checks, whose predicted branches
run beside it. (Round 1 chained name scan → colon → value scan → next line, ~40 cycles of
vector-to-scalar latency per field; Round 2 halved the time per field on 200-800 byte heads.)

**Fixed cost per head.** The usual methods are one 8-byte load (`GET `, `POST `, `HEAD `,
`PUT `: tchar then SP, what the method scan would find); a line starting `Host: ` (letters
case-folded, the colon and SP exact; law `fold_letter`) skips the name scan and the
special-name dispatch; the empty line that ends the head is one 16-bit compare before any
scan; CRLF after a value and after the version, and `": "` after a name, are 16-bit
compares; origin-form targets are decided inline. The parse keeps its state in the info
words that are only final at the end (no local array, so no stack-protector canary).
Every one of these takes exactly the decision the general path would take: the cases, the
differential fuzzer and the model check that verdicts and spans are unchanged.

**The buffer's tail.** The last bytes of the buffer are scanned by one more 16-byte load
that ends at the end of the buffer, its mask shifted past the bytes already scanned; only
a buffer shorter than 16 bytes is scanned byte by byte. Every vector load is preceded by
its own bounds condition, which the optimizer folds, so no check is left.

**Chunked bodies.** The fast path takes whole chunks (`HEX [chunk-ext] CRLF data CRLF`) in
a tight loop. Chunk extensions are checked by a DFA (`EXT_CLASS`, `EXT_NEXT` in
src/tables.clvr: 9 byte classes, 9 states, two loads per byte), which laws `ext_dfa_*`
prove equal to the grammar's state function `extStep` for every state and byte. Data of up
to 64 bytes is copied 16 bytes at a time, longer data by `memcpy`. Anything else (an
error, the last chunk, a chunk split across calls) goes through the state machine, which
runs the same DFA and reaches the same state.
