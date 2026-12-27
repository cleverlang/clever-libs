# clever-lz4 bindings

LZ4 block and frame compression and decompression from Python (`python/`), Rust (`rust/`), JavaScript and TypeScript (`js/`, WebAssembly),
Java 22+ (`java/`, the Foreign Function & Memory API) and Go (`go/`, cgo). They hold no C.

These directories are only the idiomatic layer. `tools/ffi/ship.py` builds the library straight
from LLVM IR, generates the raw declarations and the package files (`_ffi.py`, `ffi.rs`,
`Lz4Native.java`, `Cargo.toml`, `go.mod`, ...), and copies this layer on top:

```sh
python3 tools/ffi/ship.py codecs/lz4     # from the repository root: dist/lz4/{python,rust,npm,java,go}
```

```python
import clever_lz4                                      # python
f = clever_lz4.compress(data, level=9, checksum=True)  # a frame
clever_lz4.decompress(f, max_size=1 << 20)
b = clever_lz4.compress_block(data)                    # a raw block
clever_lz4.decompress_block(b, max_size=len(data))
```

```rust
let f = clever_lz4::compress(data, 9)?;                // rust
let d = clever_lz4::decompress(&f, 1 << 20)?;
```

```js
import { load } from "@cleverlang/lz4";                // js
const lz4 = await load();
lz4.decompress(lz4.compress(data, { level: 9 }), { maxSize: 2 ** 20 });
```

```java
byte[] f = CleverLz4.compress(data);                   // java
byte[] d = CleverLz4.decompress(f, 1 << 20);
```

```go
f, err := lz4.Compress(data, 9)                        // go
d, err := lz4.Decompress(f, 1<<20)
```

A frame's declared size is untrusted, so decompression takes a limit: more output is error 11.
Python, JavaScript and Java default to 256 MiB. A raw block does not record its size, so its limit
is always explicit, and a limit that is too small reads as a failed decompression (error 16).

## Tests

In `dist/lz4/`:

```sh
(cd python && PYTHONPATH=. python3 -m unittest discover -s tests)
(cd rust && cargo test)
(cd npm/@cleverlang-lz4 && npm test)
(cd go && go test ./...)
(cd java && javac --release 22 -d /tmp/clever-lz4 $(find src -name '*.java') &&
  java --enable-native-access=ALL-UNNAMED -cp /tmp/clever-lz4:src/main/resources dev.cleverlang.lz4.CleverLz4Test)
```

`npm test` runs `node --test`. From a checkout, Python also works without packaging: put
`codecs/lz4/bindings/python` on `PYTHONPATH`, and it loads the library from `dist/lz4/`, from
`CLEVER_LZ4_LIB`, or from the system's library path.
