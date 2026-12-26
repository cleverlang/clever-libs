# Direct LLVM FFI packager

`ship.py` builds one distribution per `<category>/<pkg>/ffi.toml`. The zero-C-in-git convention tracks CleverLang source, the public ABI in `include/*.h`, and hand-written wrappers under `bindings/`. Native builds go from `clever c --llvm --release` through `opt`, `llc`, `llvm-ar` and the platform linker. No generated C translation unit enters that pipeline. `clever header` supplies the export list and the Python and Java signatures. `clever rust` supplies the raw Rust declarations.

## Run locally

Use Python 3.9+ and a compiler with Direct LLVM support. Discovery checks `CLEVER_BIN`, the sibling `cleverlang/.lake/build/bin/clever`, the `worktrees/holiday-wrap/w1-lang-045` build (including adjacent worktrees), then `PATH`. Install LLVM's `opt`, `llc`, and `llvm-ar`. Linux shared objects need `ld.lld`. Build on Apple silicon with Xcode command line tools for Darwin shared libraries. Binaryen's `wasm-opt` is optional.

```sh
export PATH="/opt/homebrew/opt/llvm/bin:$PATH"
python3 -m unittest discover -s tools/ffi -v
python3 tools/ffi/ship.py crypto/pq --targets darwin-arm64
python3 tools/ffi/ship.py --all --check-headers
python3 tools/ffi/ship.py --all
python3 tools/ffi/ship.py crypto/pq --targets linux-x86_64 --x86-cpu x86-64 --size --out dist-small
```

The default targets are `darwin-arm64`, `linux-x86_64`, and `linux-arm64`. Each build replaces `<out>/<name>/`. The [FFI guide](../../docs/FFI.md) describes the resulting files and how to consume them.

## Configure a package

For example, a package can use these settings in `ffi.toml`.

```toml
[ffi]
name = "pq"
prefix = "clv_pq"
version = "0.4.0"
entry = "src/api.clvr"
description = "Post-quantum cryptography in CleverLang"
include_dir = "include"
require_noabort = false
wasm = true
wasm_mode = "direct"
```

- Run `python3 tools/ffi/ship.py crypto/pq --sync-headers` to write exactly the output of `clever header` to `<include_dir>/<prefix>.h`. Review and commit the header with ABI changes. `--check-headers` compares every `*.h` there byte for byte and exits 1 on drift. Explicitly setting `include_dir` requires the canonical header to exist. With no setting, existing headers under `include/` are checked. Both commands work with `--all` and leave built artifacts alone.
- `require_noabort = true` passes `--require-noabort` to native compilation and every Wasm attempt.
- `wasm = false` disables Wasm. The default `direct` uses `clever wasm --direct`. The `llvm` mode uses plain `clever wasm` (Clang/LLVM with temporary C on this compiler). The `both` mode tries direct first and falls back to LLVM on failure or empty output. Only one module is shipped. If all attempts fail, native packaging continues. Check `wasm_backend` in the manifest.

## Add a wrapper

Layer 1 is the generated ABI and build metadata. Layer 2 copies a package's `bindings/<language>/` tree over the corresponding scaffold. Mirror the paths below. A wrapper can replace default entry points and metadata, so keep any required package data and link settings in replacement manifests.

| Overlay | Distribution directory | Generated files kept during overlay |
| --- | --- | --- |
| `rust/` | `rust/` | `src/ffi.rs`, `lib/` |
| `python/` | `python/` | `clever_<pkg>/_ffi.py` and its sibling `lib/` |
| `node/`, then `js/` | `npm/@cleverlang-<pkg>/` | `dist/<pkg>.wasm` |
| `java/` | `java/` | `NativeLoader.java`, `<ClassName>Native.java`, `src/main/resources/META-INF/native/` |
| `go/` | `go/` | `<prefix>.h`, `lib/` |
| `swift/` | `swift/` | the C module map and generated header |

Use `pub mod ffi;` in `bindings/rust/src/lib.rs` or `from ._ffi import lib` in `bindings/python/clever_pq/__init__.py`. Add Java wrappers beside `PqNative.java` under `src/main/java/dev/cleverlang/pq/`. Keep cgo flags in the generated Go file and add wrappers in separate files. Put Swift code in `Sources/CleverPq/`.

Migrate legacy bindings as a unit. The shipper skips projects that still depend on the old C extension, JNI, cgo or Swift shim, Rust `cc::Build`, or an npm prepack step reading `../../dist/`. It reports these skips during the build.

## Release conventions

The [workflow](../../.github/workflows/ffi.yml) builds the compiler from `cleverlang/cleverlang` (set repository variable `CLEVER_REF` to pin a revision), checks headers, builds packages and runs Maven with JDK 22. Tags matching `*-v*` attach one archive per package to GitHub Releases. Registry publication is separate.

Use `@cleverlang/<pkg>` on npm, `clever-<pkg>` on PyPI and crates.io, and `dev.cleverlang:clever-<pkg>` on Maven Central for Java 22+ Panama FFM. Homebrew tap formulas install the release header and library. Go uses `github.com/cleverlang/clever-libs/go/<pkg>`. SwiftPM exposes `Clever<Pkg>` over `C<Pkg>`.

## Optimization

Linux x86-64 artifacts **require x86-64-v3 by default**. Set `--x86-cpu` to `x86-64`, `x86-64-v2`, `x86-64-v3` or `x86-64-v4` to match the deployment fleet. There is no runtime CPU dispatch. ARM and Wasm builds ignore this option.

Native builds use LLVM O3 by default. `--size` selects O2 with the `optsize` attribute. Both modes discard unused sections when linking shared libraries and keep the same Wasm optimization level. Set `KEEP_IR=1` to retain the LLVM IR, bitcode and object files. The manifest in `dist/<name>/manifest.json` records the build settings, artifacts and SHA-256 checksums.

## Per-target constants

Add optional tables to `ffi.toml` for the targets that need overrides. For example, a package with `MODE` and `WIDE` constants could use

```toml
[tuning.allowed]
MODE = [0, 1, 2]

[tuning.linux-x86_64]
MODE = 1
WIDE = true

[tuning.wasm]
MODE = 2
WIDE = false
```

Each configured target gets a temporary copy of `src/` and, when present, `clever.toml`. Each setting must match exactly one single-line `const` with a literal `Bool` or decimal `U32` initializer in `src/tuning/*.clvr`. The optional `[tuning.allowed]` lists constrain those values. Unspecified settings retain their source defaults. Keep the exported ABI identical across profiles because the C and Rust declarations are generated once from the original entry.
