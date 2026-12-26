# Using `clever-libs` in Any Language

The [shipper](../tools/ffi/ship.py) compiles CleverLang directly to LLVM IR, then uses LLVM tools and the target linker to produce static and shared libraries. The zero-C-in-git model keeps the public ABI in `include/*.h`, with no generated `.c` to compile or maintain. The same entry point supplies Rust declarations, typed Python and Java bindings, and optional WebAssembly. Host applications can still use C, cgo and Swift's Clang importer.

## Distribution names

Use the [GitHub Release archives](https://github.com/cleverlang/clever-libs/releases) or build locally. Tags matching `*-v*` trigger archive publication. The following are registry conventions for maintainers. Availability depends on each package's separate publication.

| Ecosystem | Name or installation convention |
| --- | --- |
| npm | `@cleverlang/<pkg>`, with optional native packages per platform |
| PyPI | `clever-<pkg>`, imported as `clever_<pkg>` |
| crates.io | `clever-<pkg>`, exposed as `clever_<pkg>` |
| Maven Central | `dev.cleverlang:clever-<pkg>` for Java 22+ Panama FFM |
| Homebrew | A tap formula for `clever-<pkg>` installs the header, library and pkg-config file from the release |
| Go | Module `github.com/cleverlang/clever-libs/go/<pkg>` |
| SwiftPM | Product `Clever<Pkg>` with C module `C<Pkg>` |

## 1. Building Artifacts for a Package

Use Python 3.9+, `clever` on `PATH` (or set `CLEVER_BIN`), LLVM's `opt`, `llc` and `llvm-ar`, and `ld.lld` for Linux shared libraries. Darwin shared libraries need a macOS host and SDK. Install `wasm-opt` for optional Wasm optimization.

Build all targets for `crypto/pq` with one command.

```sh
python3 tools/ffi/ship.py crypto/pq --targets darwin-arm64,linux-x86_64,linux-arm64
```

The output is organized by package and ecosystem.

```text
dist/<pkg>/
├── manifest.json            # Targets, export count, SHA-256 checksums
├── lib/<target>/            # libclv_<pkg>.a, libclv_<pkg>.dylib / .so (only exported symbols visible)
├── wasm/<pkg>.wasm          # WebAssembly module (when supported)
├── c/                       # clv_<pkg>.h + clv_<pkg>.pc (pkg-config)
├── rust/                    # Cargo.toml, build.rs, src/ffi.rs, src/lib.rs, prebuilt .a libs
├── python/                  # pyproject.toml, typed _ffi.py, py.typed and shared libraries
├── java/                    # Maven POM, Panama downcalls and META-INF/native resources
├── npm/                     # @cleverlang/<pkg> (conditional native + wasm) + per-OS optional packages
├── go/                      # go.mod, header, cgo directives and lib/<target>/*.a
└── swift/                   # Package.swift, Swift wrapper, module map and header
```

To opt a package into the pipeline, add `<category>/<pkg>/ffi.toml`.

```toml
[ffi]
name = "pq"
prefix = "clv_pq"
version = "0.4.0"
entry = "src/api.clvr"
description = "Post-quantum cryptography (ML-KEM, ML-DSA, SLH-DSA) in pure CleverLang"
include_dir = "include"
require_noabort = false
wasm = true
wasm_mode = "direct"
```

Run `python3 tools/ffi/ship.py crypto/pq --sync-headers` to refresh the public header. Use `--all --check-headers` in CI to detect drift. `require_noabort = true` requests the compiler's no-abort check for native and Wasm builds. The [packaging guide](../tools/ffi/README.md) covers tuning and fallback options. Linux x86-64 binaries require x86-64-v3 by default.

### Adding idiomatic APIs

The generated ABI is Layer 1. Add Layer 2 wrappers to the package's `bindings/` tree using distribution-relative paths. The shipper overlays `rust/`, `python/`, `java/`, `go/` and `swift/` onto the corresponding projects. `node/` and `js/` both target the root npm project, with `js/` applied last. Generated native binaries, the Wasm module, Rust declarations, Python loader, Java downcalls and Go/Swift headers are reserved.

For example, `bindings/rust/src/lib.rs` can declare `pub mod ffi;` and expose safe types in sibling modules. A custom `bindings/python/clever_pq/__init__.py` can use `from ._ffi import lib`. Add Java classes in `bindings/java/src/main/java/dev/cleverlang/pq/`.

---

## 2. Using a Package by Language

> Examples below use `pq` (`clv_pq`). Replace `pq` with any package name from `dist/` or the corresponding published registry package.

### C / C++ (`dist/<pkg>/c/`)

Link the static (`.a`) or shared (`.dylib` / `.so`) library and include `clv_<pkg>.h`.

```sh
cc app.c -Idist/pq/c -Ldist/pq/lib/darwin-arm64 -lclv_pq -Wl,-rpath,@executable_path/dist/pq/lib/darwin-arm64 -o app
# or using pkg-config:
cc app.c $(pkg-config --cflags --libs clv_pq) -o app
```

```c
#include "clv_pq.h"
#include <stdint.h>

int main(void) {
    uint8_t ek[1184] = {0};
    /* call functions declared in clv_pq.h */
    (void)pq_mlkem768_check_ek(ek);
    return 0;
}
```

### Zig

Zig imports the generated C header directly with zero wrapper code:

```zig
const pq = @cImport({
    @cInclude("clv_pq.h");
});

pub fn main() void {
    const ek = [_]u8{0} ** 1184;
    _ = pq.pq_mlkem768_check_ek(&ek);
}
```

Link with `-I dist/pq/c -L dist/pq/lib/<target> -lclv_pq` in `build.zig` (or `zig build-exe`).

### Rust (`dist/<pkg>/rust/`)

Add the crate (path dependency during local testing, or from crates.io once published).

```toml
[dependencies]
clever-pq = { path = "dist/pq/rust" }
```

```rust
use clever_pq::ffi;

fn main() {
    let ek = [0u8; 1184];
    let ok = unsafe { ffi::pq_mlkem768_check_ek(ek.as_ptr()) };
    println!("valid ek: {ok}");
}
```

`build.rs` automatically picks the prebuilt static archive for the target OS/architecture and links it statically (zero runtime `.so`/`.dylib` needed).

### Python (`dist/<pkg>/python/`)

Install locally (or from PyPI once published).

```sh
pip install ./dist/pq/python
```

```python
import ctypes
from clever_pq import lib

ek = (ctypes.c_uint8 * 1184)()
print(lib.pq_mlkem768_check_ek(ek))
```

`clever_pq._ffi` loads the host library and sets `argtypes` and `restype` for every parsed export. Primitive pointers use `ctypes.POINTER` and opaque handles use `c_void_p`. The default package re-exports `lib`. Wheels include `py.typed` and the nested `lib/<target>/` files. Build on each supported host for the corresponding platform tag.

### Java 22+ and other JVM languages (`dist/<pkg>/java/`)

Run `mvn -f dist/pq/java/pom.xml package` with JDK 22 or newer. For a published version, use the Maven dependency `dev.cleverlang:clever-pq:<version>`. The generated static methods are callable from other JVM languages as well.

```java
import dev.cleverlang.pq.PqNative;
import java.lang.foreign.Arena;

class Example {
    public static void main(String[] args) {
        try (var arena = Arena.ofConfined()) {
            var ek = arena.allocate(1184);
            System.out.println(PqNative.pq_mlkem768_check_ek(ek));
        }
    }
}
```

For a classpath application, launch with `java --enable-native-access=ALL-UNNAMED -cp ".:dist/pq/java/target/clever-pq-0.4.0.jar" Example`. The loader extracts the matching `META-INF/native/<target>/` library to a temporary file and opens it with `SymbolLookup.libraryLookup` and the global arena. Panama FFM downcalls use the C symbol names directly, without JNI glue. Java signed integers carry the same bits as C unsigned values of the same width. Pass native `MemorySegment` arguments and keep their arenas alive for as long as native code uses them.

### JavaScript / TypeScript (`@cleverlang/<pkg>`)

Each npm package uses `package.json` `"exports"` conditions so every runtime automatically gets its best target:

| Runtime | Loaded Entrypoint |
|---|---|
| Node.js, Bun, Deno | `./dist/native.mjs` (resolves per-OS optional dependency `@cleverlang/<pkg>-<os>-<arch>`) |
| Browsers, Cloudflare Workers, Edge | `./dist/wasm.mjs` (`<pkg>.wasm`) |

```sh
npm install @cleverlang/pq    # or: bun add @cleverlang/pq / pnpm add @cleverlang/pq
```

```ts
import { libraryPath } from "@cleverlang/pq/native";
import { loadWasm } from "@cleverlang/pq/wasm";

// Node / Bun / Deno (native library path for N-API / bun:ffi / Deno.dlopen):
console.log(libraryPath);

// Browsers / edge runtimes (WebAssembly):
const { instance } = await loadWasm();
```

### Go (`dist/<pkg>/go/`)

The self-contained module includes the header and prebuilt archives in `go/lib/<target>/`. Enable cgo and provide a host C compiler. Add a local `replace` directive pointing to the extracted `go/` directory during development. Exported Go APIs come from package wrappers.

```go
// See dist/pq/go/pq.go for the generated cgo CFLAGS/LDFLAGS directives.
import "github.com/cleverlang/clever-libs/go/pq"
```

### Swift (`dist/<pkg>/swift/`)

Add the package in `Package.swift`.

```swift
.package(path: "dist/pq/swift")
```

```swift
import CleverPq
```

The Swift target re-exports `CPq`. Install the matching native library in your link search path or pass `-Xlinker -L<absolute-path>/dist/pq/lib/darwin-arm64` to `swift build` in the consuming project. For a shared library, configure the runtime search path too.

### WebAssembly (`dist/<pkg>/wasm/<pkg>.wasm`)

The default direct emitter produces Wasm without C. Set `wasm_mode = "llvm"` to use the compiler's Clang/LLVM route (temporary C), or `"both"` to use that route only when direct emission fails. The single emitted module is optimized with `wasm-opt -O3 --all-features` when available. Load it in any Wasm runtime (browsers, Wasmtime, Wasmer, Cloudflare Workers, or `clever-wasm`).

---

## 3. ABI & Safety Conventions

- The generated header supplies the linker export list, including any handle-management functions.
- Follow the ownership, non-overlap and trap-handling comments in the header and Rust declarations. Runtime signatures cannot check buffer sizes or lifetimes.
- Review [SECURITY.md](../SECURITY.md) for cryptographic audit status.
