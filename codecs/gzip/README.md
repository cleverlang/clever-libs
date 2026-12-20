# gzip

Gzip header parsing (RFC 1952) and DEFLATE decompression (RFC 1951) in pure CleverLang with zero C dependencies.

## Exported API

From [`src/gzip.clvr`](src/gzip.clvr):

| Function | Description |
|---|---|
| `gzipWorkspaceSize(): U64` | Required scratch buffer size (in bytes) for `gunzip` |
| `gzipSize(src: &Bytes): U64` | Returns the expected uncompressed output size from the gzip trailer (`ISIZE`) or an error code |
| `gunzip(out: &mut Bytes, src: &Bytes, ws: &mut Bytes): U64` | Decompresses a gzip stream from `src` into `out` using caller-provided workspace `ws` |
| `gzipIsError(r: U64): Bool` | Returns `true` if `r` encodes an error |
| `gzipErrorCode(r: U64): U64` | Extracts the error code from `r` |

## Verify

```sh
clever check src/gzip.clvr
```

## License

Apache-2.0 WITH LLVM-exception (see [`../../LICENSE`](../../LICENSE)).
