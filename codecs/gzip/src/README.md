# gzip

gzip (RFC 1952) decompression in pure CleverLang: one member, one shot. The DEFLATE decoder
is clever-png's (libdeflate's fast loop, zlib's verdicts).

```clever
import gzip.*

val n = gzipSize(src)                        // ISIZE from the trailer: check it before allocating
var out = Bytes.zeros(n)
var ws = Bytes.zeros(gzipWorkspaceSize())
val r = gunzip(out, src, ws)                 // n, or an error: gzipIsError(r), gzipErrorCode(r)
```

Strict: the header's flags and CRC, the output's CRC-32 and size, no bytes after the member.
`gzipSize` reads the trailer, so for untrusted input bound it (or check the input's hash)
before allocating. Tested: byte-identical to `gunzip` on a 40 MB archive (116 MB out,
~145 ms); a flipped byte and a wrong CRC are rejected.
