# Benchmarks

clever-http (dist/clever_http.c, the drop-in file) against the HTTP/1.1 parsers
picohttpparser (h2o, commit dd573d8f), llhttp 9.4.4 (Node.js's parser, from its release C)
and httparse 1.10.1 (hyper's parser), and against the HPACK coders of nghttp2 1.71.0 and h2
0.4.20 (hyper's HTTP/2). Everything was built from source for this CPU: C with clang
`-O3 -mcpu=native`, Rust `--release` with `-C target-cpu=native`, LTO, one codegen unit.
Every implementation runs in one process on the same buffers.

## Method

`bench/run.sh` (15 rounds, 150 ms per implementation per round) under the host lock: no
other build, test or benchmark runs meanwhile. In each round the implementations take
turns, and the order rotates every round. Each runs back to back for about 150 ms of
thread CPU time, read once per batch of calls lasting at least 20 µs (reading the clock
costs as much as parsing a small head). A row gives the median MB/s of each and the median
of the per-round ratios *reference time / Clever time*: above 1, Clever is faster. A
**win** is a ratio above 1.05, a **loss** one below 0.95, and anything in between a **tie**.
Before timing, every output is checked: the parsers agree on each head's length and field
count, the chunked decoders on the decoded bytes, and each HPACK list decodes.

What each implementation does per call:

- **Heads.** Every parser returns the method, the target, the version and each field's name
  and value spans (64 slots). Clever also checks and reports the framing (Content-Length,
  Transfer-Encoding, Host, Connection, keep-alive). picohttpparser and httparse do not
  interpret fields. llhttp is reset, gets the head through its callbacks (`on_method`,
  `on_url`, `on_header_field`, `on_header_value`, recording the same spans), and runs its
  own framing checks. httparse uses its uninitialized-headers API, so it does not pay to
  initialize slots.
- **Chunked bodies** (64 KiB of data, decoded to one contiguous buffer). Clever decodes from
  the input to an output buffer. picohttpparser decodes in place, so each of its calls
  first restores the input with `memcpy`, which is timed inside its column; the `memcpy`
  column times that copy alone. llhttp's parser state after the head is restored by a struct
  copy, and its `on_body` callback copies to the output. httparse calls `parse_chunk_size`
  per chunk, copies the data, and calls `parse_headers` for the trailers.
- **HPACK.** A browsing session over one connection: 64 requests to one origin and the
  64 responses, `bench/corpus.py`. Decode: the session as nghttp2's deflater encodes it,
  each block decoded with a fresh decoder per pass (Clever's context initialized,
  `nghttp2_hd_inflate_new`/`del`, h2's `Decoder::new`), each field's name and value copied
  out. Encode: every list with a fresh encoder per pass, Huffman when shorter. Clever uses
  nghttp2's indexing policy, so the blocks are the same size. h2 encodes prepared `Header`
  values, cloned as from a `HeaderMap`. MB/s counts the bytes of the names and values.
- **WebAssembly.** `clever wasm --direct` (Clever's own verified emitter) against `clever
  wasm` (the LLVM route, SIMD128), in Node with `--no-maglev`, on the same corpus.

## Round 2 (current: commit after 74ff7f3; 15 rounds, 150 ms; Apple M5 Max; clang 21; cleverlang 1e23a4d5)

Raw logs: `bench/results/2026-11-23-round2-native.txt`, `bench/results/2026-11-23-round2-wasm.txt`;
tables by `bench/report.py`. Round 1's logs are `bench/results/2026-11-23-round1-*.txt`.

### request head

| input | Clever MB/s | ns per call | pico MB/s | pico time / Clever | httparse MB/s | httparse time / Clever | llhttp MB/s | llhttp time / Clever |
|---|---|---|---|---|---|---|---|---|
| `req-browser-get.http` (821 bytes, 15 fields) | 8744 | 93.9 | 4642 | 1.901 win | 4465 | 1.997 win | 3419 | 2.566 win |
| `req-curl-get.http` (88 bytes, 3 fields) | 4651 | 18.9 | 3322 | 1.403 win | 3137 | 1.480 win | 1461 | 3.188 win |
| `req-pico-bench.http` (703 bytes, 9 fields) | 11149 | 63.1 | 5028 | 2.209 win | 6626 | 1.691 win | 4299 | 2.599 win |
| `req-post-json.http` (782 bytes, 10 fields) | 11148 | 70.1 | 5154 | 2.166 win | 6292 | 1.770 win | 4377 | 2.548 win |
| `req-small-get.http` (37 bytes, 1 fields) | 3387 | 10.9 | 3373 | 1.001 tie | 2731 | 1.238 win | 980 | 3.444 win |

### response head

| input | Clever MB/s | ns per call | pico MB/s | pico time / Clever | httparse MB/s | httparse time / Clever | llhttp MB/s | llhttp time / Clever |
|---|---|---|---|---|---|---|---|---|
| `resp-api.http` (749 bytes, 15 fields) | 8019 | 93.4 | 4491 | 1.785 win | 4355 | 1.844 win | 3048 | 2.620 win |
| `resp-chunked.http` (192 bytes, 6 fields) | 5133 | 37.4 | 3686 | 1.392 win | 3296 | 1.539 win | 1624 | 3.163 win |
| `resp-nginx.http` (238 bytes, 8 fields) | 5016 | 47.4 | 3608 | 1.395 win | 2876 | 1.749 win | 1777 | 2.819 win |

### chunked body

| input | Clever MB/s | ns per call | pico MB/s | pico time / Clever | llhttp MB/s | llhttp time / Clever | httparse MB/s | httparse time / Clever | memcpy MB/s | memcpy time / Clever |
|---|---|---|---|---|---|---|---|---|---|---|
| `chunked-64k-16384.bin` (65595 bytes to 65536) | 108760 | 603.1 | 53661 | 2.024 win | 109705 | 0.989 tie | 113738 | 0.956 tie | 130193 | 0.835 (yardstick) |
| `chunked-64k-256.bin` (67890 bytes to 65536) | 49139 | 1381.6 | 28708 | 1.714 win | 27372 | 1.797 win | 34024 | 1.441 win | 131555 | 0.374 (yardstick) |
| `chunked-64k-32.bin` (82250 bytes to 65536) | 7781 | 10570.2 | 6286 | 1.232 win | 4627 | 1.672 win | 5605 | 1.387 win | 132243 | 0.059 (yardstick) |
| `chunked-64k-4096.bin` (65691 bytes to 65536) | 96075 | 683.7 | 51356 | 1.870 win | 80814 | 1.186 win | 95545 | 1.012 tie | 127139 | 0.755 (yardstick) |

### hpack decode

| input | Clever MB/s | ns per call | nghttp2 MB/s | nghttp2 time / Clever | h2 MB/s | h2 time / Clever |
|---|---|---|---|---|---|---|
| `hpack-responses.txt` (64 blocks, 5736 bytes encoded, 20665 decoded) | 1309 | 15789.9 | 738 | 1.773 win | 718 | 1.811 win |
| `hpack-session.txt` (64 blocks, 3243 bytes encoded, 44217 decoded) | 3278 | 13489.0 | 2202 | 1.486 win | 1714 | 1.909 win |

### hpack encode

| input | Clever MB/s | ns per call | nghttp2 MB/s | nghttp2 time / Clever | h2 MB/s | h2 time / Clever |
|---|---|---|---|---|---|---|
| `hpack-responses.txt` (64 lists, 20665 bytes; blocks: clever 5736, nghttp2 5736, h2 5736) | 959 | 21557.8 | 826 | 1.161 win | 702 | 1.369 win |
| `hpack-session.txt` (64 lists, 44217 bytes; blocks: clever 3243, nghttp2 3243, h2 7276) | 2586 | 17097.5 | 2670 | 0.969 tie | 1421 | 1.815 win |

### Round 2 summary (wins / ties / losses of Clever, a win or a loss is more than 5%)

| reference | wins | ties | losses |
|---|---|---|---|
| pico | 11 | 1 | 0 |
| httparse | 10 | 2 | 0 |
| llhttp | 11 | 1 | 0 |
| nghttp2 | 3 | 1 | 0 |
| h2 | 4 | 0 | 0 |

### WebAssembly: `clever wasm --direct` against the LLVM route (Node --no-maglev)

| workload | input | LLVM MB/s | direct MB/s | direct time / LLVM |
|---|---|---|---|---|
| request head | `req-browser-get.http` | 1011 | 3763 | 0.268 |
| request head | `req-curl-get.http` | 485 | 1306 | 0.370 |
| request head | `req-pico-bench.http` | 1418 | 4546 | 0.312 |
| request head | `req-post-json.http` | 1544 | 4555 | 0.338 |
| request head | `req-small-get.http` | 409 | 799 | 0.511 |
| response head | `resp-api.http` | 727 | 3370 | 0.216 |
| response head | `resp-chunked.http` | 484 | 1754 | 0.276 |
| response head | `resp-nginx.http` | 562 | 1827 | 0.308 |
| chunked body | `chunked-64k-16384.bin` | 57912 | 74833 | 0.774 |
| chunked body | `chunked-64k-256.bin` | 34324 | 9015 | 3.811 |
| chunked body | `chunked-64k-32.bin` | 8381 | 2112 | 3.965 |
| chunked body | `chunked-64k-4096.bin` | 57998 | 42245 | 1.369 |
| hpack encode | `hpack-responses.txt` | 687 | 501 | 1.370 |
| hpack decode | `hpack-responses.txt` | 980 | 797 | 1.229 |
| hpack encode | `hpack-session.txt` | 1906 | 1252 | 1.523 |
| hpack decode | `hpack-session.txt` | 2566 | 2022 | 1.273 |

## Round 1 → Round 2

`python3 -I bench/compare.py` on the two rounds' logs. Same machine, same corpus, same
references, same method. Every check is the same in both rounds, and Round 2 fuzzing on
the same seed gives the same verdict on every input.

| workload | input | Clever ns, round 1 → 2 | speedup | reference time / Clever, round 1 → 2 |
|---|---|---|---|---|
| request head | `req-browser-get.http` | 178.2 → 93.9 | 1.90x | pico 1.02 → **1.90**, httparse 1.07 → **2.00**, llhttp 1.35 → **2.57** |
| request head | `req-curl-get.http` | 24.1 → 18.9 | 1.28x | pico 1.14 → **1.40**, httparse 1.16 → **1.48**, llhttp 2.54 → **3.19** |
| request head | `req-pico-bench.http` | 112.2 → 63.1 | 1.78x | pico 1.25 → **2.21**, httparse 0.96 → **1.69**, llhttp 1.45 → **2.60** |
| request head | `req-post-json.http` | 111.3 → 70.1 | 1.59x | pico 1.37 → **2.17**, httparse 1.07 → **1.77**, llhttp 1.58 → **2.55** |
| request head | `req-small-get.http` | 12.8 → 10.9 | 1.17x | pico 0.87 → **1.00**, httparse 1.05 → **1.24**, llhttp 2.94 → **3.44** |
| response head | `resp-api.http` | 161.6 → 93.4 | 1.73x | pico 1.04 → **1.78**, httparse 1.02 → **1.84**, llhttp 1.41 → **2.62** |
| response head | `resp-chunked.http` | 55.8 → 37.4 | 1.49x | pico 0.93 → **1.39**, httparse 1.07 → **1.54**, llhttp 2.00 → **3.16** |
| response head | `resp-nginx.http` | 73.1 → 47.4 | 1.54x | pico 0.90 → **1.40**, httparse 1.12 → **1.75**, llhttp 1.70 → **2.82** |
| chunked body | `chunked-64k-16384.bin` | 605.1 → 603.1 | 1.00x | pico 2.05 → **2.02**, llhttp 0.99 → **0.99**, httparse 0.96 → **0.96** |
| chunked body | `chunked-64k-256.bin` | 2312.5 → 1381.6 | 1.67x | pico 1.06 → **1.71**, llhttp 1.08 → **1.80**, httparse 0.85 → **1.44** |
| chunked body | `chunked-64k-32.bin` | 15817.0 → 10570.2 | 1.50x | pico 0.82 → **1.23**, llhttp 1.13 → **1.67**, httparse 0.93 → **1.39** |
| chunked body | `chunked-64k-4096.bin` | 716.6 → 683.7 | 1.05x | pico 1.81 → **1.87**, llhttp 1.10 → **1.19**, httparse 0.97 → **1.01** |
| hpack decode | `hpack-responses.txt` | 16217.8 → 15789.9 | 1.03x | nghttp2 1.75 → **1.77**, h2 1.78 → **1.81** |
| hpack decode | `hpack-session.txt` | 13870.7 → 13489.0 | 1.03x | nghttp2 1.49 → **1.49**, h2 1.84 → **1.91** |
| hpack encode | `hpack-responses.txt` | 21513.1 → 21557.8 | 1.00x | nghttp2 1.18 → **1.16**, h2 1.40 → **1.37** |
| hpack encode | `hpack-session.txt` | 16914.6 → 17097.5 | 0.99x | nghttp2 0.98 → **0.97**, h2 1.85 → **1.81** |

Round 1: 30 wins, 8 ties, 6 losses. Round 2: 39 wins, 5 ties, 0 losses.

| wasm workload | input | LLVM MB/s, round 1 → 2 | direct MB/s, round 1 → 2 | direct time / LLVM, round 1 → 2 |
|---|---|---|---|---|
| request head | `req-browser-get.http` | 676 → 1011 | 2471 → 3763 | 0.274 → 0.268 |
| request head | `req-curl-get.http` | 286 → 485 | 991 → 1306 | 0.289 → 0.370 |
| request head | `req-pico-bench.http` | 921 → 1418 | 3151 → 4546 | 0.293 → 0.312 |
| request head | `req-post-json.http` | 996 → 1544 | 3145 → 4555 | 0.316 → 0.338 |
| request head | `req-small-get.http` | 193 → 409 | 614 → 799 | 0.316 → 0.511 |
| response head | `resp-api.http` | 558 → 727 | 2300 → 3370 | 0.243 → 0.216 |
| response head | `resp-chunked.http` | 382 → 484 | 1425 → 1754 | 0.268 → 0.276 |
| response head | `resp-nginx.http` | 419 → 562 | 1305 → 1827 | 0.319 → 0.308 |
| chunked body | `chunked-64k-16384.bin` | 58413 → 57912 | 74508 → 74833 | 0.783 → 0.774 |
| chunked body | `chunked-64k-256.bin` | 24262 → 34324 | 6271 → 9015 | 3.874 → 3.811 |
| chunked body | `chunked-64k-32.bin` | 5406 → 8381 | 1245 → 2112 | 4.351 → 3.965 |
| chunked body | `chunked-64k-4096.bin` | 57845 → 57998 | 41706 → 42245 | 1.387 → 1.369 |
| hpack encode | `hpack-responses.txt` | 690 → 687 | 500 → 501 | 1.380 → 1.370 |
| hpack decode | `hpack-responses.txt` | 969 → 980 | 794 → 797 | 1.221 → 1.229 |
| hpack encode | `hpack-session.txt` | 1927 → 1906 | 1243 → 1252 | 1.550 → 1.523 |
| hpack decode | `hpack-session.txt` | 2520 → 2566 | 1956 → 2022 | 1.286 → 1.273 |

### What changed in Round 2

- **One scan per field line on the critical path.** In Round 1 each field line was a chain:
  a vector name scan, then the colon, then a vector value scan from the colon, then the
  next line. That chain was about 40 cycles of vector-to-scalar latency per field.
  picohttpparser's byte loops resolve through predicted branches, so they do not pay it,
  and they won on short heads. In Round 2 the value scan starts at the line's start: the
  name (tchar), the colon and SP contain no byte that stops a value scan. So the first
  stop from the line start is the end of the value, and the name scan and the checks run
  beside it. This step alone turned the short responses from losses into wins (nginx's
  response 0.86 to 1.37 in the variant runs). With the next item, times per head fell 1.2
  to 1.9x.
- **Less fixed cost per head.** Each of these takes exactly the general path's decision:
  - the usual methods are one 8-byte load;
  - a `Host: ` line skips its name scan and the special-name dispatch;
  - the empty line ending the head, the CRLFs and `": "` are 16-bit compares;
  - origin-form targets are decided inline;
  - the parse state lives in the info words (no local array, no stack canary).
  The 37-byte GET went from 12.8 to 10.9 ns: from a loss (0.87) to a tie (1.00).
- **Chunk extensions by a DFA in the fast path.** In Round 1 every chunk with an extension
  left the fast path for the byte-at-a-time state machine, at about 47 ns per chunk. Both
  small-chunk inputs carry an extension on every tenth chunk. Round 2 checks extensions
  with a table DFA, two loads per byte, inside the fast path. Laws `ext_dfa_*` prove the
  DFA equal to the grammar's state function for every state and byte. The 32-byte chunks
  went from 0.82 to 1.23 against picohttpparser, the 256-byte ones from 0.85 to 1.44
  against httparse.

## Reading the results

**Heads.** Clever is ahead of every parser on every head except one tie: the 37-byte GET
against picohttpparser (1.00). On the longer heads it is 1.4 to 2.2 times picohttpparser's
speed, 1.5 to 2.0 times httparse's, and 2.5 to 3.4 times llhttp's. It still does more per
call than picohttpparser and httparse: it checks the framing (Content-Length,
Transfer-Encoding, Host, keep-alive) and writes 16 info words. On the 37-byte GET that is
where the remaining time goes.

**Chunked bodies.** With large chunks the copy dominates. Clever, llhttp and httparse copy
once and tie at 16 KiB; at 4 KiB Clever is ahead of llhttp (1.19) and level with httparse.
picohttpparser decodes in place, so its column also carries the `memcpy` that restores its
input (the `memcpy` column times that copy alone), and it runs at about half the speed.
With small chunks Clever now leads every reference, while still checking every extension
byte against the grammar. picohttpparser skips to the end of the line and httparse ignores
extension bytes.

**HPACK.** Unchanged from Round 1; the differences are within noise. Decoding is 1.49 to
1.91 times nghttp2's and h2's speed: a 12-bit table gives up to two Huffman symbols per
lookup, where both read 4 bits per step. Encoding uses nghttp2's indexing policy and gives
blocks of the same size, byte count for byte count. It is ahead of nghttp2 on the responses
(1.16) and level on the requests (0.97), and ahead of h2 on both (1.37, 1.81).

**WebAssembly.** The direct emitter's lead on heads holds, and both routes got faster
with the native changes. The LLVM route gained 1.3 to 2.1x on heads (the browser GET from
676 to 1011 MB/s, the 37-byte GET from 193 to 409). `--direct` is still 2.0 to 4.6 times
the LLVM route on heads, and still slower on small chunks (3.8 to 4.0x) and on HPACK (1.2
to 1.5x): it scalarizes the vector copies and compares, and its constant `lookup16` tables
become one memory read per lane.

## Summary

| against | Round 2 wins | ties | losses | Round 1 (wins / ties / losses) |
|---|---|---|---|---|
| picohttpparser | 11 | 1 (the 37-byte GET) | 0 | 6 / 2 / 4 |
| httparse | 10 | 2 (16 KiB and 4 KiB chunks) | 0 | 6 / 4 / 2 |
| llhttp | 11 | 1 (16 KiB chunks) | 0 | 11 / 1 / 0 |
| nghttp2 (HPACK) | 3 | 1 (encoding requests) | 0 | 3 / 1 / 0 |
| h2 (HPACK) | 4 | 0 | 0 | 4 / 0 / 0 |
| in all (44 rows) | **39** | **5** | **0** | 30 / 8 / 6 |

WebAssembly, `--direct` against LLVM: 9 rows faster (every head, 16 KiB chunks), 7 slower
(small and 4 KiB chunks, HPACK), as in Round 1.
