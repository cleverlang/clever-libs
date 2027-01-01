# clever-libs

Pure [CleverLang](https://github.com/cleverlang/cleverlang) libraries with zero C core dependencies — covering cryptography, compression, data formats, media, networking, and embedded storage.

The [Direct LLVM distribution pipeline](tools/ffi/ship.py) compiles CleverLang source to native libraries and WebAssembly. Its zero-C-in-git convention keeps only generated ABI declarations in `include/*.h`. Generated `.c` files stay out of Git. [GitHub Releases](https://github.com/cleverlang/clever-libs/releases) carry the binaries, checksums, and language packages.

## Packages

### Cryptography (`crypto/`)
| Package | Description |
|---|---|
| [`crypto/pq`](crypto/pq) | Post-quantum cryptography (ML-KEM, ML-DSA, SLH-DSA) |
| [`crypto/tls`](crypto/tls) | Sans-I/O TLS 1.3 client and server |
| [`crypto/passcheck`](crypto/passcheck) | Password strength estimator (`zxcvbn`-style) and EFF Diceware passphrase generator |
| [`crypto/x509`](crypto/x509) | ASN.1 DER parser and RFC 5280 / WebPKI certificate path verifier *(preview)* |
| [`crypto/auth`](crypto/auth) | CBOR / CTAP2 canonical encoding and authentication primitives *(preview)* |
| [`crypto/ssh`](crypto/ssh) | SSHv2 transport and authentication core *(preview)* |
| [`crypto/wg`](crypto/wg) | WireGuard protocol core *(preview)* |
| [`crypto/kdf`](crypto/kdf) | HMAC, HKDF and PBKDF2 over SHA-256 *(preview)* |
| [`crypto/sasl`](crypto/sasl) | SCRAM-SHA-256 client (RFC 5802, RFC 7677) and ASCII SASLprep *(preview)* |

> See [`SECURITY.md`](SECURITY.md) for cryptographic audit status and vulnerability reporting.

### Compression & Archives (`codecs/`)
| Package | Description |
|---|---|
| [`codecs/zstd`](codecs/zstd) | Zstandard compression and decompression |
| [`codecs/brotli`](codecs/brotli) | Brotli encoding and decoding |
| [`codecs/gzip`](codecs/gzip) | Gzip header parsing and DEFLATE decompression |
| [`codecs/zip`](codecs/zip) | ZIP and ZIP64 archive reader and writer |
| [`codecs/tar`](codecs/tar) | POSIX.1-2001 PAX / USTAR / OCI archive reader and writer |
| [`codecs/lz4`](codecs/lz4) | LZ4 block and frame codec *(preview)* |

### Data Formats & Text (`formats/`)
| Package | Description |
|---|---|
| [`formats/json`](formats/json) | Iterative RFC 8259 JSON validator, minifier, parser, and query engine |
| [`formats/yaml`](formats/yaml) | YAML validator, YAML-to-JSON converter, and JSON-to-YAML emitter |
| [`formats/markdown`](formats/markdown) | CommonMark / GFM to HTML renderer and heading outline extractor |
| [`formats/regex`](formats/regex) | Linear-time regular expression engine *(preview)* |
| [`formats/utf8`](formats/utf8) | UTF-8 validation, UTF-8/UTF-16LE transcoding, and Base64 *(preview)* |
| [`formats/proto`](formats/proto) | Protocol Buffers (proto3) wire codec and `.proto` support *(preview)* |

### Media & Documents (`media/`)
| Package | Description |
|---|---|
| [`media/png`](media/png) | PNG decoder and encoder (incl. Adam7 interlacing, palettes) |
| [`media/jpeg`](media/jpeg) | Baseline, extended-sequential, and progressive JPEG codec |
| [`media/pdf`](media/pdf) | PDF structure inspector and rewriter |

### Networking (`net/`)
| Package | Description |
|---|---|
| [`net/io`](net/io) | Async TCP, UDP, and file I/O with structured tasks, timers, and framing |
| [`net/http`](net/http) | HTTP/1.1 head parser, chunked decoder, and HPACK |
| [`net/https`](net/https) | TLS 1.3 and plain TCP client streams |
| [`net/web`](net/web) | Pooled HTTP/1.1 client over TLS 1.3 or plain TCP |
| [`net/dns`](net/dns) | DNS wire parser/encoder and DNSSEC validator *(preview)* |
| [`net/quic`](net/quic) | QUIC v1 and HTTP/3 / QPACK protocol core *(preview)* |
| [`net/libp2p`](net/libp2p) | libp2p transport and protocol stack *(preview)* |

### Embedded Storage (`data/`)
| Package | Description |
|---|---|
| [`data/db`](data/db) | Embedded, transactional, ordered key-value store *(preview)* |

## Migrated Repositories

Several previously standalone repositories were consolidated here with full git histories preserved:

- `cleverlang/clever-pq` → [`crypto/pq`](crypto/pq)
- `cleverlang/clever-tls13` → [`crypto/tls`](crypto/tls)
- `cleverlang/clever-zstd` → [`codecs/zstd`](codecs/zstd)
- `cleverlang/clever-lz4` → [`codecs/lz4`](codecs/lz4)
- `cleverlang/clever-json` → [`formats/json`](formats/json)
- `cleverlang/clever-regex` → [`formats/regex`](formats/regex)
- `cleverlang/clever-https` → [`net/https`](net/https)
- `cleverlang/clever-web` → [`net/web`](net/web)

Standalone servers, databases, and runtimes remain in their own repositories: `cleverlang`, `clever-js`, `clever-wasm`, `cleverc`, `clever-redis`, `clever-sqlite`, `clever-server`, and `clever-postgres`.

## Multi-Platform FFI Packaging

Run the shipper from the repository root to build native archives, shared libraries, Wasm, and bindings for C/C++/Zig, Rust, typed Python, Java 22+ Panama FFM, JavaScript/TypeScript, Go, and Swift.

```sh
python3 tools/ffi/ship.py crypto/pq --targets darwin-arm64,linux-x86_64,linux-arm64
```

See the [FFI guide](docs/FFI.md) for language examples and registry names. The [packaging guide](tools/ffi/README.md) covers prerequisites, header checks, and adding idiomatic wrappers under `bindings/`.

## License

Licensed under **Apache-2.0 WITH LLVM-exception** (see [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE)). Individual packages may include their own license files and notices.
