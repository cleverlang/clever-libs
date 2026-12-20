# Using `clever-libs` in Any Language

Every library in `clever-libs` is written in pure [CleverLang](https://github.com/cleverlang/cleverlang) with zero C core dependencies. One build pipeline (`tools/ffi/ship.py`) compiles each package directly via LLVM IR and WebAssembly into ready-to-use artifacts for **C/C++/Zig, Rust, Python, JavaScript/TypeScript, Go, Swift, and Wasm**.

---

## 1. Building Artifacts for a Package

Prerequisites:
- `clever` on `PATH` (or set `CLEVER_BIN`)
- LLVM tools: `opt`, `llc`, `llvm-ar`, and `ld.lld` (for Linux `.so` cross-linking)
- Optional: `wasm-opt` (runs `-O3 --all-features` on emitted `.wasm` modules)

Build all targets for a package (e.g. `crypto/pq`):

```sh
python3 tools/ffi/ship.py crypto/pq --targets darwin-arm64,linux-x86_64,linux-arm64
```

This outputs:

```text
dist/<pkg>/
├── manifest.json            # Targets, export count, SHA-256 checksums
├── lib/<target>/            # libclv_<pkg>.a, libclv_<pkg>.dylib / .so (only exported symbols visible)
├── wasm/<pkg>.wasm          # Direct WebAssembly module (when supported)
├── c/                       # clv_<pkg>.h + clv_<pkg>.pc (pkg-config)
├── rust/                    # Cargo.toml, build.rs, src/ffi.rs, src/lib.rs, prebuilt .a libs
├── python/                  # pyproject.toml, clever_<pkg>/__init__.py, bundled shared libs
├── npm/                     # @cleverlang/<pkg> (conditional native + wasm) + per-OS optional packages
├── go/                      # go.mod, clv_<pkg>.h, <pkg>.go (cgo)
└── swift/                   # Package.swift, module.modulemap, header
```

To opt any package into the pipeline, add `<category>/<pkg>/ffi.toml`:

```toml
[ffi]
name = "pq"
prefix = "clv_pq"
version = "0.4.0"
entry = "src/api.clvr"
description = "Post-quantum cryptography (ML-KEM, ML-DSA, SLH-DSA) in pure CleverLang"
wasm = true
```

---

## 2. Using a Package by Language

> Examples below use `pq` (`clv_pq`). Replace `pq` with any package name from `dist/` or the corresponding published registry package.

### C / C++ (`dist/<pkg>/c/`)

Link the static (`.a`) or shared (`.dylib` / `.so`) library and include `clv_<pkg>.h`:

```sh
cc app.c -Idist/pq/c -Ldist/pq/lib/darwin-arm64 -lclv_pq -Wl,-rpath,@executable_path/dist/pq/lib/darwin-arm64 -o app
# or using pkg-config:
cc app.c $(pkg-config --cflags --libs clv_pq) -o app
```

```c
#include "clv_pq.h"
#include <stdint.h>

int main(void) {
    uint8_t ek[1184];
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
    var ek: [1184]u8 = undefined;
    _ = pq.pq_mlkem768_check_ek(&ek);
}
```

Link with `-I dist/pq/c -L dist/pq/lib/<target> -lclv_pq` in `build.zig` (or `zig build-exe`).

### Rust (`dist/<pkg>/rust/`)

Add the crate (path dependency during local testing, or from crates.io once published):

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

Install locally (or from PyPI once published):

```sh
pip install ./dist/pq/python
```

```python
import ctypes
from clever_pq import lib

lib.pq_mlkem768_check_ek.argtypes = [ctypes.c_char_p]
lib.pq_mlkem768_check_ek.restype = ctypes.c_bool

ek = bytes(1184)
print(lib.pq_mlkem768_check_ek(ek))
```

The package automatically selects the bundled `darwin-arm64`, `linux-x86_64`, or `linux-arm64` shared library for the current host.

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

In **CleverJS**, use the native `clever:*` built-in directly with zero FFI overhead.

### Go (`dist/<pkg>/go/`)

```go
// See dist/pq/go/pq.go for the generated cgo CFLAGS/LDFLAGS directives.
import "github.com/cleverlang/clever-libs/go/pq"
```

### Swift (`dist/<pkg>/swift/`)

Add the package in `Package.swift`:

```swift
.package(path: "dist/pq/swift")
```

```swift
import CPq
```

### WebAssembly (`dist/<pkg>/wasm/<pkg>.wasm`)

The emitted `.wasm` module is standalone and optimized with `wasm-opt -O3 --all-features` when available. Load it in any Wasm runtime (browsers, Wasmtime, Wasmer, Cloudflare Workers, or `clever-wasm`).

---

## 3. ABI & Safety Conventions

- **Symbol visibility:** Only functions explicitly declared `export fun` (and listed in the generated C header) are exported in `.dylib` / `.so` builds; all internal symbols are hidden.
- **No C runtime sprawl:** Libraries compile straight from CleverLang LLVM IR; undefined symbols are minimal (e.g. `memcpy` / `bzero` on `crypto/pq`).
- **Host obligations:** Always follow the ownership, non-overlap, and trap-handling comments emitted at the top of each function declaration in `clv_<pkg>.h` and `src/ffi.rs`.
- **Cryptographic packages:** Review [`../SECURITY.md`](../SECURITY.md) regarding audit status.
