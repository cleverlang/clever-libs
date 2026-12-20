# web: an HTTP client for CleverLang

HTTP/1.1 over TLS 1.3 (the `https` package, on `tls13`) or plain TCP: pooled keep-alive
connections, chunked and gzip bodies, redirects, and a request builder you chain.

```clever
import web.*
import std.json.{jsonObject, jsonStr}

fun main(io: Io): U8 {
  val (out, err, inp, fs, clock, rng, net, args) = io
  var http = webClient()                       // pooled, reused across sends

  val r = http.send(net, rng, clock, get("https://pkg.cleverlang.org/v1/search").query("q", "json"))
  if (r.failed()) { err.println(r.err.utf8); return 1u8 }
  val first = r.json().get("hits")?.at(0u64)?.get("name")?.asStr() ?: "?"

  val p = http.send(net, rng, clock,
    post("https://example.test/items").bearer(token).json(jsonObject().with("name", jsonStr("x"))))
  if (!p.ok()) { val d = p.describe(); err.println(d.utf8) }   // "401 not logged in"

  http.close(net)
  0u8
}
```

**Requests**: `get` `head` `post` `put` `patch` `delete` (or `request(method, url)`), then
`.header(name, value)` `.query(k, v)` `.bearer(token)` `.json(value)` `.text(s)`
`.body(bytes, contentType)` `.timeout(ms)` `.noRedirects()`. A single request can be sent
without a client: `get(url).send(net, rng, clock)`.

**Responses**: `status`, `body`, `url` (after redirects), `ok()` (2xx), `failed()` (no response;
`err` says why), `header(name)`, `text()`, `json()`, `describe()`.

**Client**: `webClient()` then `.trust(der)` (adds an anchor ahead of the built-in ones),
`.trustOnly(anchors)`, `.timeout(ms)`, `.connectTimeout(ms)`, `.userAgent(s)`, `.redirects(n)`,
`.gzip(on)`, `.idle(n)`.

The client follows up to 5 redirects, turns a 303 into a GET, and drops `Authorization` when the
host changes. A pooled connection that went stale is retried once on a new connection.

TLS comes from `tls13`, which supports ChaCha20-Poly1305 with X25519MLKEM768 or X25519, Ed25519 or
ECDSA P-256 server certificates, and one trust anchor per connection (no chain building). Each
anchor is tried in turn on `unknown_ca`. The built-in anchors are Google Trust Services WE1 and
WE2, which cover Cloudflare-fronted hosts such as pkg.cleverlang.org.

## Tests

`examples/test` (36 checks) runs against a local server (`bench/server` in the development
scratch: plain HTTP, TLS 1.3 with a pinned self-signed P-256 certificate, and a raw socket that
sends broken responses). It covers:

- redirects: 302, 303 POST→GET, 307 keeping the body, `Authorization` dropped on a host change,
  loops
- gzip, HEAD, 204, 304, 103, chunked bodies, and bodies read to the end of the stream
- re-sending on a stale pooled connection, and never re-sending after a time out
- `maxBody`
- nine hostile responses: each comes back as a failed `Response`, never a trap. They include a
  20-digit chunk size, 19- and 20-digit Content-Lengths, a head, chunk or body cut off, bad gzip,
  and two Content-Lengths.

## Speed

Measured on an Apple Silicon Mac under heavy unrelated load (load average about 70) against a
local Go server, with sequential requests. Each cell is the median of 5 runs, with the range in
brackets; the clients ran interleaved, so compare across a row more than with other
measurements. clever-web is a `--release` build.

| | clever-web | Go net/http | Bun fetch | Node fetch |
|---|---|---|---|---|
| small GET, keep-alive, HTTP | **67 µs** (66–102) | 139 µs (139–153) | 221 µs (153–242) | 220 µs (204–224) |
| small GET, keep-alive, HTTPS | **98 µs** (94–106) | 129 µs (124–186) | 265 µs (239–289) | 238 µs (231–242) |
| new HTTPS connection per request | 1.35 ms | 1.39 ms | 1.03 ms¹ | 3.1 ms |
| 1 MiB body, HTTP | 2.5 GB/s | 2.7 GB/s | 1.3 GB/s | 0.85 GB/s |
| 1 MiB body, HTTPS | 491 MB/s | **1.13 GB/s** | 811 MB/s | 525 MB/s |
| chunked 1 MiB, HTTPS | 454 MB/s | **1.02 GB/s** | 657 MB/s | 431 MB/s |

Per request, clever-web is as fast as or faster than Go, and faster than Bun and Node. Its
handshakes take about as long as Go's: X25519MLKEM768 plus an ECDSA P-256 check. On large
HTTPS bodies it runs at about half Go's speed. tls13 decrypts with ChaCha20-Poly1305 in
software, while the other clients negotiated AES-128-GCM, which uses the CPU's AES
instructions. The cipher is the likely cause, but it has not been measured on its own.

¹ Bun ran with certificate verification off.

Reproduce with `examples/bench`: `bench URL N [fresh] [ca=cert.der]`.

## License

clever-web is licensed under the [Apache License 2.0 with LLVM Exceptions](LICENSE) (`Apache-2.0 WITH LLVM-exception`), like the rest of CleverLang. It covers every version of this repository, including commits made before the license file was added. See [NOTICE](NOTICE).
