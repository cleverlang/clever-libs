#!/usr/bin/env python3
"""The benchmark corpus of BENCHMARKS.md, written to DIR (deterministic: no randomness that
is not seeded, no dates that change):

  req-*.http      request heads: a minimal GET, curl's GET, a browser GET (Chrome's 15
                  fields), picohttpparser's bench.c request, a POST to a JSON API with a JWT
  resp-*.http     response heads: nginx serving a static file, a JSON API response (CORS,
                  cookies, caching), a chunked response
  chunked-*.bin   chunked bodies of 64 KiB: chunks of 16 KiB, 4 KiB, 256 bytes and 32 bytes
                  (the last two with an extension on every tenth chunk), then a trailer
  hpack-session.txt
                  an HTTP/2 browsing session: 64 requests to one origin (a page, its scripts,
                  styles, images, API calls), header lists separated by an empty line,
                  "name<TAB>value" per field
  hpack-responses.txt
                  the 64 responses to them

    python3 -I bench/corpus.py DIR
"""
import os
import random
import sys

CHROME_UA = ("Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/537.36 (KHTML, like Gecko) "
             "Chrome/131.0.0.0 Safari/537.36")


def crlf(lines):
    return ("\r\n".join(lines) + "\r\n\r\n").encode()


def requests():
    jwt = ("eyJhbGciOiJSUzI1NiIsInR5cCI6IkpXVCIsImtpZCI6IjEyMzQ1Njc4OTAifQ."
           "eyJzdWIiOiJ1c2VyXzhmM2E5YzJkIiwiaXNzIjoiaHR0cHM6Ly9hdXRoLmV4YW1wbGUuY29tIiwiYXVkIjoiYXBpLmV4YW1wbGUuY29tIiwi"
           "ZXhwIjoxNzM1Njg5NjAwLCJpYXQiOjE3MzU2ODYwMDAsInNjb3BlIjoib3JkZXJzOndyaXRlIG9yZGVyczpyZWFkIn0."
           "Xk2pQ9vR7sT1uW3yZ5aB8cD0eF2gH4iJ6kL8mN0oP2qR4sT6uV8wX0yZ2aB4cD6eF8gH0iJ2kL4mN6oP8qR0sT2uV4wX6yZ8aB0cD2eF4g")
    return {
        "req-small-get": crlf(["GET / HTTP/1.1", "Host: example.com"]),
        "req-curl-get": crlf(["GET /index.html HTTP/1.1", "Host: www.example.com", "User-Agent: curl/8.7.1",
                              "Accept: */*"]),
        "req-browser-get": crlf([
            "GET /assets/js/app.3f9c2a1b.js?v=20241123 HTTP/1.1",
            "Host: www.example.com",
            "Connection: keep-alive",
            'sec-ch-ua: "Google Chrome";v="131", "Chromium";v="131", "Not_A Brand";v="24"',
            "sec-ch-ua-mobile: ?0",
            'sec-ch-ua-platform: "macOS"',
            "User-Agent: " + CHROME_UA,
            "Accept: */*",
            "Sec-Fetch-Site: same-origin",
            "Sec-Fetch-Mode: no-cors",
            "Sec-Fetch-Dest: script",
            "Referer: https://www.example.com/products/widgets?category=tools&sort=price",
            "Accept-Encoding: gzip, deflate, br, zstd",
            "Accept-Language: en-US,en;q=0.9,de;q=0.8",
            "Cookie: _ga=GA1.1.1234567890.1700000000; session_id=8f3a9c2d7e1b4a6f9c0d2e4f6a8b0c1d; "
            "theme=dark; _gid=GA1.2.987654321.1732320000; consent=analytics%3Dtrue%26ads%3Dfalse",
            "If-None-Match: W/\"5d8e-18c0a9b2f40\"",
        ]),
        "req-pico-bench": crlf([
            "GET /wp-content/uploads/2010/03/hello-kitty-darth-vader-pink.jpg HTTP/1.1",
            "Host: www.kittyhell.com",
            "User-Agent: Mozilla/5.0 (Macintosh; U; Intel Mac OS X 10.6; ja-JP-mac; rv:1.9.2.3) Gecko/20100401 Firefox/3.6.3 Pathtraq/0.9",
            "Accept: text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8",
            "Accept-Language: ja,en-us;q=0.7,en;q=0.3",
            "Accept-Encoding: gzip,deflate",
            "Accept-Charset: Shift_JIS,utf-8;q=0.7,*;q=0.7",
            "Keep-Alive: 115",
            "Connection: keep-alive",
            "Cookie: wp_ozh_wsa_visits=2; wp_ozh_wsa_visit_lasttime=xxxxxxxxxx; "
            "__utma=xxxxxxxxx.xxxxxxxxxx.xxxxxxxxxx.xxxxxxxxxx.xxxxxxxxxx.x; "
            "__utmz=xxxxxxxxx.xxxxxxxxxx.x.x.utmccn=(referral)|utmcsr=reader.livedoor.com|utmcct=/reader/|utmcmd=referral",
        ]),
        "req-post-json": crlf([
            "POST /api/v2/orders?idempotency=true HTTP/1.1",
            "Host: api.example.com",
            "User-Agent: example-sdk-python/4.12.0 (Python 3.12.7; Linux x86_64)",
            "Content-Type: application/json; charset=utf-8",
            "Content-Length: 348",
            "Accept: application/json",
            "Authorization: Bearer " + jwt,
            "X-Request-Id: 7c9e6679-7425-40de-944b-e07fc1f90ae7",
            "Idempotency-Key: 4f1b8e0a-2c3d-4e5f-8a9b-0c1d2e3f4a5b",
            "Accept-Encoding: gzip",
            "Connection: keep-alive",
        ]),
    }


def responses():
    return {
        "resp-nginx": crlf([
            "HTTP/1.1 200 OK",
            "Server: nginx/1.27.2",
            "Date: Sat, 23 Nov 2024 12:00:00 GMT",
            "Content-Type: text/html",
            "Content-Length: 615",
            "Last-Modified: Tue, 02 Oct 2024 15:40:12 GMT",
            "Connection: keep-alive",
            'ETag: "66fd6a6c-267"',
            "Accept-Ranges: bytes",
        ]),
        "resp-api": crlf([
            "HTTP/1.1 201 Created",
            "Date: Sat, 23 Nov 2024 12:00:00 GMT",
            "Content-Type: application/json; charset=utf-8",
            "Content-Length: 1532",
            "Connection: keep-alive",
            "Location: https://api.example.com/api/v2/orders/ord_8f3a9c2d7e1b",
            "Cache-Control: no-store, no-cache, must-revalidate, private",
            "Access-Control-Allow-Origin: https://www.example.com",
            "Access-Control-Allow-Credentials: true",
            "Access-Control-Expose-Headers: X-Request-Id, X-RateLimit-Remaining",
            "Vary: Origin, Accept-Encoding",
            "X-Request-Id: 7c9e6679-7425-40de-944b-e07fc1f90ae7",
            "X-RateLimit-Limit: 1000",
            "X-RateLimit-Remaining: 997",
            "Strict-Transport-Security: max-age=63072000; includeSubDomains; preload",
            "Set-Cookie: session_id=8f3a9c2d7e1b4a6f9c0d2e4f6a8b0c1d; Path=/; Secure; HttpOnly; SameSite=Lax",
        ]),
        "resp-chunked": crlf([
            "HTTP/1.1 200 OK",
            "Date: Sat, 23 Nov 2024 12:00:00 GMT",
            "Content-Type: application/x-ndjson",
            "Transfer-Encoding: chunked",
            "Connection: keep-alive",
            "Cache-Control: no-cache",
            "X-Accel-Buffering: no",
        ]),
    }


def chunked(total, size, ext_every):
    rnd = random.Random(size)
    data = bytes(rnd.randrange(32, 127) for _ in range(total))
    out = bytearray()
    for k, i in enumerate(range(0, total, size)):
        piece = data[i:i + size]
        ext = ";seq=%d;sig=\"ab\\\"cd\"" % k if ext_every and k % ext_every == 0 else ""
        out += b"%x%s\r\n" % (len(piece), ext.encode()) + piece + b"\r\n"
    out += b"0\r\nX-Checksum: 9c0d2e4f\r\n\r\n"
    return bytes(out)


def session():
    rnd = random.Random(7541)
    paths = ["/", "/products/widgets?category=tools&sort=price"]
    kinds = []
    for i in range(10):
        kinds.append(("script", "/assets/js/chunk-%02d.%08x.js" % (i, rnd.getrandbits(32)), "*/*"))
    for i in range(6):
        kinds.append(("style", "/assets/css/s%02d.%08x.css" % (i, rnd.getrandbits(32)), "text/css,*/*;q=0.1"))
    for i in range(30):
        kinds.append(("image", "/images/p/%d/%06d-%dw.webp" % (i % 7, rnd.getrandbits(20), [320, 640, 1280][i % 3]),
                      "image/avif,image/webp,image/apng,image/svg+xml,image/*,*/*;q=0.8"))
    for i in range(16):
        kinds.append(("empty", "/api/v2/cart?ts=%d&rid=%08x" % (1732363200000 + 37 * i, rnd.getrandbits(32)),
                      "application/json"))
    reqs, resps = [], []
    for k, p in enumerate(paths + [x[1] for x in kinds]):
        dest, accept = ("document", "text/html,application/xhtml+xml,application/xml;q=0.9,image/avif,image/webp,*/*;q=0.8") \
            if k < 2 else (kinds[k - 2][0], kinds[k - 2][2])
        h = [(":method", "GET"), (":authority", "www.example.com"), (":scheme", "https"), (":path", p),
             ("sec-ch-ua", '"Google Chrome";v="131", "Chromium";v="131", "Not_A Brand";v="24"'),
             ("sec-ch-ua-mobile", "?0"), ("sec-ch-ua-platform", '"macOS"'), ("user-agent", CHROME_UA),
             ("accept", accept), ("sec-fetch-site", "same-origin" if k else "none"), ("sec-fetch-mode", "navigate" if k < 2 else "cors"),
             ("sec-fetch-dest", dest), ("referer", "https://www.example.com" + paths[min(k, 1)] if k else ""),
             ("accept-encoding", "gzip, deflate, br, zstd"), ("accept-language", "en-US,en;q=0.9,de;q=0.8"),
             ("cookie", "_ga=GA1.1.1234567890.1700000000; session_id=8f3a9c2d7e1b4a6f9c0d2e4f6a8b0c1d; theme=dark"),
             ("priority", "u=0, i" if k < 2 else "u=1, i")]
        reqs.append([(n, v) for (n, v) in h if v != ""])
        ctype = {"document": "text/html; charset=utf-8", "script": "application/javascript", "style": "text/css",
                 "image": "image/webp", "empty": "application/json"}[dest]
        resps.append([(":status", "200"), ("date", "Sat, 23 Nov 2024 12:00:%02d GMT" % (k % 60)),
                      ("content-type", ctype), ("content-length", str(1000 + rnd.getrandbits(16))),
                      ("cache-control", "public, max-age=31536000, immutable" if dest in ("script", "style", "image") else "no-cache"),
                      ("etag", '"%016x"' % rnd.getrandbits(64)), ("server", "envoy"), ("vary", "Accept-Encoding"),
                      ("x-request-id", "%08x-%04x-4%03x-a%03x-%012x" % (rnd.getrandbits(32), rnd.getrandbits(16), rnd.getrandbits(12),
                                                                    rnd.getrandbits(12), rnd.getrandbits(48))),
                      ("strict-transport-security", "max-age=63072000; includeSubDomains; preload"),
                      ("alt-svc", 'h3=":443"; ma=86400')])
    return reqs, resps


def main(argv):
    d = argv[1]
    os.makedirs(d, exist_ok=True)
    for name, b in list(requests().items()) + list(responses().items()):
        open(os.path.join(d, name + ".http"), "wb").write(b)
    for size, ext in ((16384, 0), (4096, 0), (256, 10), (32, 10)):
        open(os.path.join(d, "chunked-64k-%d.bin" % size), "wb").write(chunked(65536, size, ext))
    reqs, resps = session()
    for name, lists in (("hpack-session.txt", reqs), ("hpack-responses.txt", resps)):
        with open(os.path.join(d, name), "w") as f:
            for l in lists:
                for (n, v) in l:
                    f.write("%s\t%s\n" % (n, v))
                f.write("\n")
    print("corpus: %s" % d)


if __name__ == "__main__":
    main(sys.argv)
