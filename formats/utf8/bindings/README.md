# clever-utf8 bindings

UTF-8 validation and counting from Python (`python/`), Rust (`rust/`), JavaScript and TypeScript (`js/`, WebAssembly),
Java 22+ (`java/`, the Foreign Function & Memory API) and Go (`go/`, cgo). They hold no C.

These directories are only the idiomatic layer. `tools/ffi/ship.py` builds the library straight
from LLVM IR, generates the raw declarations and the package files (`_ffi.py`, `ffi.rs`,
`Utf8Native.java`, `Cargo.toml`, `go.mod`, ...), and copies this layer on top:

```sh
python3 tools/ffi/ship.py formats/utf8     # from the repository root: dist/utf8/{python,rust,npm,java,go}
```

```python
import clever_utf8                       # python
clever_utf8.is_valid(b"ab\xff")          # False
clever_utf8.count("aé€😀".encode())      # 4
```

```rust
let s: &str = clever_utf8::validate(bytes)?;   // rust: Err has .code and .position
```

```js
import { load } from "@cleverlang/utf8";       // js
const utf8 = await load();
utf8.count(new TextEncoder().encode("aé€😀")); // 4
```

```java
CleverUtf8.validate(bytes);              // java: throws Utf8Exception
```

```go
n, err := utf8.Count(b)                  // go
```

`count` is the number of code points; `utf16_len` (`utf16Length`, `UTF16Len`) the length in UTF-16
code units. An error has its code and the byte offset of the bad character. Transcoding and Base64
are only in the C API so far.

## Tests

In `dist/utf8/`:

```sh
(cd python && PYTHONPATH=. python3 -m unittest discover -s tests)
(cd rust && cargo test)
(cd npm/@cleverlang-utf8 && npm test)
(cd go && go test ./...)
(cd java && javac --release 22 -d /tmp/clever-utf8 $(find src -name '*.java') &&
  java --enable-native-access=ALL-UNNAMED -cp /tmp/clever-utf8:src/main/resources dev.cleverlang.utf8.CleverUtf8Test)
```

`npm test` runs `node --test`. From a checkout, Python also works without packaging: put
`formats/utf8/bindings/python` on `PYTHONPATH`, and it loads the library from `dist/utf8/`, from
`CLEVER_UTF8_LIB`, or from the system's library path.
