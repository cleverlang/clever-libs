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

## Results (15 rounds, 150 ms; Apple M5 Max; clang 21; cleverlang 1e23a4d5)

Raw logs: `bench/results/2026-11-23-native.txt`, `bench/results/2026-11-23-wasm.txt`; tables by `bench/report.py`.

### request head

| input | Clever MB/s | ns per call | pico MB/s | pico time / Clever | httparse MB/s | httparse time / Clever | llhttp MB/s | llhttp time / Clever |
|---|---|---|---|---|---|---|---|---|
| `req-browser-get.http` (821 bytes, 15 fields) | 4608 | 178.2 | 4522 | 1.020 tie | 4300 | 1.072 win | 3407 | 1.354 win |
| `req-curl-get.http` (88 bytes, 3 fields) | 3648 | 24.1 | 3201 | 1.137 win | 3155 | 1.155 win | 1435 | 2.538 win |
| `req-pico-bench.http` (703 bytes, 9 fields) | 6263 | 112.2 | 4995 | 1.253 win | 6537 | 0.956 tie | 4313 | 1.451 win |
| `req-post-json.http` (782 bytes, 10 fields) | 7027 | 111.3 | 5127 | 1.370 win | 6534 | 1.074 win | 4448 | 1.584 win |
| `req-small-get.http` (37 bytes, 1 fields) | 2899 | 12.8 | 3331 | 0.866 loss | 2743 | 1.054 win | 989 | 2.936 win |

### response head

| input | Clever MB/s | ns per call | pico MB/s | pico time / Clever | httparse MB/s | httparse time / Clever | llhttp MB/s | llhttp time / Clever |
|---|---|---|---|---|---|---|---|---|
| `resp-api.http` (749 bytes, 15 fields) | 4634 | 161.6 | 4456 | 1.042 tie | 4565 | 1.016 tie | 3288 | 1.408 win |
| `resp-chunked.http` (192 bytes, 6 fields) | 3442 | 55.8 | 3706 | 0.930 loss | 3234 | 1.068 win | 1719 | 2.003 win |
| `resp-nginx.http` (238 bytes, 8 fields) | 3256 | 73.1 | 3630 | 0.900 loss | 2920 | 1.117 win | 1910 | 1.702 win |

### chunked body

| input | Clever MB/s | ns per call | pico MB/s | pico time / Clever | llhttp MB/s | llhttp time / Clever | httparse MB/s | httparse time / Clever | memcpy MB/s | memcpy time / Clever |
|---|---|---|---|---|---|---|---|---|---|---|
| `chunked-64k-16384.bin` (65595 bytes to 65536) | 108401 | 605.1 | 52835 | 2.048 win | 109505 | 0.990 tie | 113525 | 0.956 tie | 129423 | 0.837 (yardstick) |
| `chunked-64k-256.bin` (67890 bytes to 65536) | 29358 | 2312.5 | 27890 | 1.056 win | 27240 | 1.077 win | 34358 | 0.855 loss | 131187 | 0.225 (yardstick) |
| `chunked-64k-32.bin` (82250 bytes to 65536) | 5200 | 15817.0 | 6318 | 0.819 loss | 4591 | 1.129 win | 5557 | 0.933 loss | 131940 | 0.040 (yardstick) |
| `chunked-64k-4096.bin` (65691 bytes to 65536) | 91665 | 716.6 | 51041 | 1.806 win | 83523 | 1.100 win | 94174 | 0.974 tie | 126648 | 0.737 (yardstick) |

### hpack decode

| input | Clever MB/s | ns per call | nghttp2 MB/s | nghttp2 time / Clever | h2 MB/s | h2 time / Clever |
|---|---|---|---|---|---|---|
| `hpack-responses.txt` (64 blocks, 5736 bytes encoded, 20665 decoded) | 1274 | 16217.8 | 729 | 1.751 win | 720 | 1.779 win |
| `hpack-session.txt` (64 blocks, 3243 bytes encoded, 44217 decoded) | 3188 | 13870.7 | 2146 | 1.488 win | 1728 | 1.845 win |

### hpack encode

| input | Clever MB/s | ns per call | nghttp2 MB/s | nghttp2 time / Clever | h2 MB/s | h2 time / Clever |
|---|---|---|---|---|---|---|
| `hpack-responses.txt` (64 lists, 20665 bytes; blocks: clever 5736, nghttp2 5736, h2 5736) | 961 | 21513.1 | 820 | 1.179 win | 690 | 1.397 win |
| `hpack-session.txt` (64 lists, 44217 bytes; blocks: clever 3243, nghttp2 3243, h2 7276) | 2614 | 16914.6 | 2657 | 0.984 tie | 1415 | 1.848 win |

### summary (wins / ties / losses of Clever, a win or a loss is more than 5%)

| reference | wins | ties | losses |
|---|---|---|---|
| pico | 6 | 2 | 4 |
| httparse | 6 | 4 | 2 |
| llhttp | 11 | 1 | 0 |
| nghttp2 | 3 | 1 | 0 |
| h2 | 4 | 0 | 0 |

### WebAssembly: `clever wasm --direct` against the LLVM route (Node --no-maglev)

| workload | input | LLVM MB/s | direct MB/s | direct time / LLVM |
|---|---|---|---|---|
| request head | `req-browser-get.http` | 676 | 2471 | 0.274 |
| request head | `req-curl-get.http` | 286 | 991 | 0.289 |
| request head | `req-pico-bench.http` | 921 | 3151 | 0.293 |
| request head | `req-post-json.http` | 996 | 3145 | 0.316 |
| request head | `req-small-get.http` | 193 | 614 | 0.316 |
| response head | `resp-api.http` | 558 | 2300 | 0.243 |
| response head | `resp-chunked.http` | 382 | 1425 | 0.268 |
| response head | `resp-nginx.http` | 419 | 1305 | 0.319 |
| chunked body | `chunked-64k-16384.bin` | 58413 | 74508 | 0.783 |
| chunked body | `chunked-64k-256.bin` | 24262 | 6271 | 3.874 |
| chunked body | `chunked-64k-32.bin` | 5406 | 1245 | 4.351 |
| chunked body | `chunked-64k-4096.bin` | 57845 | 41706 | 1.387 |
| hpack encode | `hpack-responses.txt` | 690 | 500 | 1.380 |
| hpack decode | `hpack-responses.txt` | 969 | 794 | 1.221 |
| hpack encode | `hpack-session.txt` | 1927 | 1243 | 1.550 |
| hpack decode | `hpack-session.txt` | 2520 | 1956 | 1.286 |

## Reading the results

**Request and response heads.** Clever is ahead of llhttp on every head (1.35 to 2.94).
Against picohttpparser and httparse, Clever's lead grows with the head: on the long
requests (700 to 800 bytes) it is 1.02 to 1.37 times picohttpparser's speed. There the
16-byte scans of names and values pay, and llhttp, httparse and picohttpparser stop more
often per field. On the shortest heads the fixed cost per call decides, and Clever does
more per call. It recognizes the fields that frame the message, validates `Host`, checks
CL/TE/Host/keep-alive at the end of the head, and writes 16 info words. picohttpparser
and httparse only split the head. That is the loss against picohttpparser on the 37-byte
GET (12.8 ns against 11.1) and on the two short responses (0.90, 0.93); httparse, also
leaner, still trails Clever there.

**Chunked bodies.** With large chunks the copy dominates. Clever, llhttp and httparse copy
once and tie. picohttpparser decodes in place, so its column also carries the `memcpy`
that restores its input (shown alone in the last column), and it runs at half the speed.
With small chunks the per-chunk work decides. In both small-chunk inputs every tenth chunk
carries an extension (`;seq=N;sig="ab\"cd"`). Clever checks each extension byte by byte
against the RFC 9112 grammar, quoted-pairs included. picohttpparser skips to the end of the
line, and httparse ignores every byte of an extension. Clever loses on 32-byte chunks to
picohttpparser (0.82) and httparse (0.93), and on 256-byte chunks to httparse (0.86). It
ties or wins every other chunked row.

**HPACK.** Decoding is 1.49 to 1.85 times nghttp2's and h2's speed. A 12-bit table gives up
to two Huffman symbols per lookup, where both read 4 bits per step, and integers in the
prefix are read in one step. Encoding uses nghttp2's indexing policy and gives blocks of
the same size, byte count for byte count (3243 and 5736 bytes). It is ahead of nghttp2 on
the responses (1.18) and level with it on the requests (0.98), and ahead of h2 on both
(1.40, 1.85). h2's own encoding choices give request blocks 2.2 times larger.

**WebAssembly.** The two routes split by workload. On heads, Clever's own `--direct`
emitter is 3.1 to 4.1 times faster than the LLVM route. The scanners' masks use a 16-bit
lane shift and an even-byte shuffle, the idiom NEON runs as one `SHRN`. SIMD128 has no
such instruction, and the LLVM route's lowering of it (and of the `lookup16` tables) is
the likely cost; this was not profiled further. The direct emitter scalarizes vectors, and
its constant `lookup16` tables become one memory read per lane. On chunked bodies with
small chunks the direct route is 3.9 to 4.4 times slower: each 16-byte vector copy of a
short chunk becomes 16 byte loads and stores. On HPACK it is 1.2 to 1.55 times slower.

## Summary

| against | wins | ties | losses |
|---|---|---|---|
| picohttpparser | 6 | 2 | 4 (the 37-byte GET, two short responses, 32-byte chunks) |
| httparse | 6 | 4 | 2 (32- and 256-byte chunks with extensions) |
| llhttp | 11 | 1 | 0 |
| nghttp2 (HPACK) | 3 | 1 | 0 |
| h2 (HPACK) | 4 | 0 | 0 |
| in all | 30 | 8 | 6 (of 44 rows) |

WebAssembly, `--direct` against LLVM: 9 rows faster (every head, 16 KiB chunks), 7 slower
(small and 4 KiB chunks, HPACK).
