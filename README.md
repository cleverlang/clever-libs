# clever-libs

Consolidated monorepo of **30 pure-CleverLang libraries** (zero C core dependencies), imported with full git histories preserved via `git subtree`.

Standalone servers, databases, and runtimes live in their own repositories (`cleverlang`, `clever-js`, `clever-wasm`, `cleverc`, `clever-redis`, `clever-sqlite`, `clever-server`, `clever-postgres`).

## Packages

### `crypto/`
| Path | Original Repo | Status |
|---|---|---|
| [`crypto/pq`](crypto/pq) | `cleverlang/clever-pq` (public, 4★, 1 fork) | Launch-ready (FFI flagship) |
| [`crypto/tls`](crypto/tls) | `cleverlang/clever-tls13` (public, 1★) | Launch-ready |
| [`crypto/passcheck`](crypto/passcheck) | `clever-passcheck` | Launch-ready |
| [`crypto/x509`](crypto/x509) | `cleverlang/clever-x509` | Preview (needs `clever.toml` + FFI façade) |
| [`crypto/auth`](crypto/auth) | `cleverlang/clever-auth` | Preview |
| [`crypto/ssh`](crypto/ssh) | `cleverlang/clever-ssh` | Preview |
| [`crypto/wg`](crypto/wg) | `clever-wg` | Preview |

> **Security notice:** See [`SECURITY.md`](SECURITY.md). Cryptographic packages in `crypto/` have not yet undergone an independent third-party cryptographic audit.

### `codecs/`
| Path | Original Repo | Status |
|---|---|---|
| [`codecs/zstd`](codecs/zstd) | `cleverlang/clever-zstd` (public) | Launch-ready |
| [`codecs/brotli`](codecs/brotli) | `clever-brotli` | Launch-ready |
| [`codecs/gzip`](codecs/gzip) | `clever-gzip` | Launch-ready (needs README) |
| [`codecs/zip`](codecs/zip) | `clever-zip` | Launch-ready |
| [`codecs/tar`](codecs/tar) | `cleverlang/clever-tar` | Launch-ready |
| [`codecs/lz4`](codecs/lz4) | `cleverlang/clever-lz4` (public) | Preview (needs `clever.toml`) |

### `formats/`
| Path | Original Repo | Status |
|---|---|---|
| [`formats/json`](formats/json) | `cleverlang/clever-json` (public, 1★) | Launch-ready |
| [`formats/yaml`](formats/yaml) | `clever-yaml` | Launch-ready |
| [`formats/markdown`](formats/markdown) | `clever-markdown` | Launch-ready |
| [`formats/regex`](formats/regex) | `cleverlang/clever-regex` (public, 1★) | Preview (needs `clever.toml`) |
| [`formats/utf8`](formats/utf8) | `cleverlang/clever-utf8` | Preview |
| [`formats/proto`](formats/proto) | `cleverlang/clever-proto` | Preview |

### `media/`
| Path | Original Repo | Status |
|---|---|---|
| [`media/png`](media/png) | `cleverlang/clever-png` | Launch-ready |
| [`media/jpeg`](media/jpeg) | `cleverlang/clever-jpeg` | Launch-ready |
| [`media/pdf`](media/pdf) | `clever-pdf` | Launch-ready |

### `net/`
| Path | Original Repo | Status |
|---|---|---|
| [`net/io`](net/io) | `cleverlang/cleverio` | Launch-ready |
| [`net/http`](net/http) | `cleverlang/clever-http` | Launch-ready |
| [`net/https`](net/https) | `cleverlang/clever-https` (public) | Launch-ready |
| [`net/web`](net/web) | `cleverlang/clever-web` (public) | Launch-ready |
| [`net/dns`](net/dns) | `cleverlang/clever-dns` | Preview |
| [`net/quic`](net/quic) | `cleverlang/clever-quic` | Preview |
| [`net/libp2p`](net/libp2p) | `clever-libp2p` | Preview |

### `data/`
| Path | Original Repo | Status |
|---|---|---|
| [`data/db`](data/db) | `cleverlang/clever-db` | Preview (embedded KV store; includes `src/laws.proofs.json`) |

## License

Apache-2.0 WITH LLVM-exception (see [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE)).
