# clever-http

HTTP/1.1 head parsing, streaming chunk decoding and HPACK in pure CleverLang 0.5 (0 C implementation files, 0 `unsafe` in the parser).

The caller supplies the input, result arrays and codec state. The parser
returns offsets into the original input rather than allocating strings. It
rejects conflicting lengths, requests with both `Transfer-Encoding` and
`Content-Length`, and missing or duplicate HTTP/1.1 `Host` fields.

## Parse a request

Save this as `main.clvr` in a program with `http` as a path dependency on this
checkout. The example prints `/health`. The header array reserves four words
per field: name offset, name length, value offset and value length.

```clever
import http.{clever_http_parse_request, clever_http_is_incomplete, clever_http_is_error}

fun main(io: Io): U8 {
  val (out, err, inp, fs, clock, rng, net, args) = io
  val request = b"GET /health HTTP/1.1\r\nHost: example.org\r\n\r\n"
  var info: Array<U64, 16> = [0u64; 16]
  var fields: Array<U32, 4> = [0u32; 4]
  val n = clever_http_parse_request(request, info, fields)
  if (clever_http_is_incomplete(n)) { return 2u8 }
  if (clever_http_is_error(n)) { return 1u8 }
  out.write(request.sub(info[3], info[4]))
  0u8
}
```

On incomplete input, retain the buffer, append more bytes and parse again.
On success, `n` is the end of the head; use the framing result before
consuming the body. Keep the input alive while using spans. The [API](src/api.clvr)
also exposes response and trailer parsing, a stateful chunk decoder and the
HPACK encoder and decoder. Maintain a separate HPACK context per direction.

## Architecture and verified invariants

**17 Huffman laws proven.** Both law files passed `clever check` and the
vacuity audit reported no vacuous guards. The main file has 86 laws, of
which 56 have bit-vector proofs in source, 23 use `decide` and
[7 are test-only](tests/tested_laws.txt). The compiler stalled in automatic
totality inference (`Rec.autoTotals`) before returning a proof report for
that file. No bit-vector proof is counted as verified on this toolchain.
A guard witness does not prove the conclusion.

| Module | Verification status | Properties |
|---|---:|---|
| [Head, chunk and HPACK laws](src/laws.clvr) | Type-checked; proof run incomplete | Character tables, numeric accumulation bounds, chunk-extension transitions, result codes, HPACK integer widths and static lookup. |
| [Huffman laws](src/huff_laws.clvr) | 17 closed | Canonical and prefix-free codes, EOS, decode-table entries and the slow path. |

These properties do not prove the whole parser or an HTTP connection. The
[design notes](docs/DESIGN.md) describe layouts and framing policy. The
C and Wasm that `tools/dist.sh` builds, the ABI header in `include/` and external test harnesses are
separate from the Clever implementation.

## Build and verify

From this repository with `clever`, Lean and `cadical` on `PATH`:

```sh
clever check src/api.clvr
clever check src/laws.clvr
clever check src/huff_laws.clvr
clever prove src/huff_laws.clvr -o /tmp/huffman.proofs.json
clever laws src/laws.clvr --vacuity -n 100 --seed 1
clever laws src/huff_laws.clvr --vacuity -n 100 --seed 1
# Full proof attempt; subject to the compiler limitation above.
clever prove src/laws.clvr --cache out/prove-cache -o /tmp/http.proofs.json
```

The library does not define an executable entry point. Build the example
from the **consumer** directory on Apple silicon:

```sh
clever check main.clvr
clever c main.clvr --exe --platform darwin-arm64 --llvm --cleverlibc -o demo
```

## License

[Apache License 2.0 with LLVM Exceptions](LICENSE) (`Apache-2.0 WITH LLVM-exception`).
