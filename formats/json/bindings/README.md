# clever-json bindings

JSON validation, parsing, minification and tape queries from Python (`python/`), Rust (`rust/`), JavaScript and TypeScript (`js/`, WebAssembly),
Java 22+ (`java/`, the Foreign Function & Memory API) and Go (`go/`, cgo). They hold no C.

These directories are only the idiomatic layer. `tools/ffi/ship.py` builds the library straight
from LLVM IR, generates the raw declarations and the package files (`_ffi.py`, `ffi.rs`,
`JsonNative.java`, `Cargo.toml`, `go.mod`, ...), and copies this layer on top:

```sh
python3 tools/ffi/ship.py formats/json     # from the repository root: dist/json/{python,rust,npm,java,go}
```

```python
import clever_json                       # python
doc = clever_json.parse('{"user": {"ids": [7, 8]}}')
doc.root["user"]["ids"][1].to_python()   # 8
doc.pointer("/user/ids/0").to_python()   # 7
clever_json.is_valid("[1,]")             # False
```

```rust
let doc = clever_json::parse(br#"{"user": {"ids": [7, 8]}}"#)?;            // rust
assert_eq!(doc.pointer("/user/ids/1").and_then(|v| v.as_i64()), Some(8));
```

```js
import { load } from "@cleverlang/json";                                   // js
const json = await load();
json.parse('{"user": {"ids": [7, 8]}}').pointer("/user/ids/1").toJS();     // 8
```

```java
var doc = CleverJson.parse("{\"user\": {\"ids\": [7, 8]}}");               // java
doc.pointer("/user/ids/1").orElseThrow().asLong();                         // 8
```

```go
doc, err := json.Parse([]byte(`{"user": {"ids": [7, 8]}}`))                // go
v, err := doc.Pointer("/user/ids/1")                                       // v.Interface() == int64(8)
```

`minify` does not validate. Integers that fit 64 bits stay exact in every wrapper (a JavaScript
integer beyond the safe range is a BigInt). `get` and the pointers find the first of repeated
keys; whole-value conversions keep the last, as `JSON.parse` does. Errors carry the codes of the
[package README](../README.md).

## Tests

In `dist/json/`:

```sh
(cd python && PYTHONPATH=. python3 -m unittest discover -s tests)
(cd rust && cargo test)
(cd npm/@cleverlang-json && npm test)
(cd go && go test ./...)
(cd java && javac --release 22 -d /tmp/clever-json $(find src -name '*.java') &&
  java --enable-native-access=ALL-UNNAMED -cp /tmp/clever-json:src/main/resources dev.cleverlang.json.CleverJsonTest)
```

`npm test` runs `node --test`, under `--no-maglev` (Node 24's Maglev hangs at exit on the json module). From a checkout, Python also works without packaging: put
`formats/json/bindings/python` on `PYTHONPATH`, and it loads the library from `dist/json/`, from
`CLEVER_JSON_LIB`, or from the system's library path.
