# clever-zstd bindings

Zstandard frame compression and decompression from Python (`python/`), Rust (`rust/`), JavaScript and TypeScript (`js/`, WebAssembly),
Java 22+ (`java/`, the Foreign Function & Memory API) and Go (`go/`, cgo). They hold no C.

These directories are only the idiomatic layer. `tools/ffi/ship.py` builds the library straight
from LLVM IR, generates the raw declarations and the package files (`_ffi.py`, `ffi.rs`,
`ZstdNative.java`, `Cargo.toml`, `go.mod`, ...), and copies this layer on top:

```sh
python3 tools/ffi/ship.py codecs/zstd     # from the repository root: dist/zstd/{python,rust,npm,java,go}
```

```python
import clever_zstd                                     # python
c = clever_zstd.compress(data, level=3, checksum=True)
clever_zstd.decompress(c, max_size=1 << 20)
```

```rust
let c = clever_zstd::compress(data, 3)?;               // rust
let d = clever_zstd::decompress(&c, 1 << 20)?;
```

```js
import { load } from "@cleverlang/zstd";               // js
const zstd = await load();
zstd.decompress(zstd.compress(data, { level: 3 }), { maxSize: 2 ** 20 });
```

```java
byte[] c = CleverZstd.compress(data, 3, true);         // java
byte[] d = CleverZstd.decompress(c, 1 << 20);
```

```go
c, err := zstd.Compress(data, 3)                       // go
d, err := zstd.Decompress(c, 1<<20)
```

The declared content size is untrusted, so decompression takes a limit: more output is error 70.
Python, JavaScript and Java default to 256 MiB. The wrappers call the `_ws` functions with their
own workspaces; dictionaries and streaming are only in the C API so far.

## Tests

In `dist/zstd/`:

```sh
(cd python && PYTHONPATH=. python3 -m unittest discover -s tests)
(cd rust && cargo test)
(cd npm/@cleverlang-zstd && npm test)
(cd go && go test ./...)
(cd java && javac --release 22 -d /tmp/clever-zstd $(find src -name '*.java') &&
  java --enable-native-access=ALL-UNNAMED -cp /tmp/clever-zstd:src/main/resources dev.cleverlang.zstd.CleverZstdTest)
```

`npm test` runs `node --test`. From a checkout, Python also works without packaging: put
`codecs/zstd/bindings/python` on `PYTHONPATH`, and it loads the library from `dist/zstd/`, from
`CLEVER_ZSTD_LIB`, or from the system's library path.
