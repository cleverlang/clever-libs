# `tools/ffi` — Multi-Platform FFI Packaging Pipeline

Builds zero-C static (`.a`) and shared (`.dylib` / `.so`) libraries directly from CleverLang LLVM IR (`clever c --llvm --release`), emits C/Rust declarations (`clever header` / `clever rust`), builds direct Wasm modules (`clever wasm --direct`), and generates package scaffolds for:

- **C / C++ / Zig** (`dist/<pkg>/c/`) — header + `pkg-config` `.pc` file
- **Rust** (`dist/<pkg>/rust/`) — `Cargo.toml`, `build.rs`, `src/ffi.rs`, prebuilt static libs
- **Python** (`dist/<pkg>/python/`) — `pyproject.toml` + `ctypes` loader over bundled shared libs
- **JavaScript / TypeScript** (`dist/<pkg>/npm/@cleverlang-<pkg>`) — dual native + Wasm conditional `"exports"` with per-platform `optionalDependencies` (`@cleverlang/<pkg>-darwin-arm64`, `@cleverlang/<pkg>-linux-x64-gnu`, `@cleverlang/<pkg>-linux-arm64-gnu`)
- **Go** (`dist/<pkg>/go/`) — `go.mod` + `cgo` bridge
- **Swift** (`dist/<pkg>/swift/`) — `Package.swift` + `module.modulemap`

## Prerequisites

- `clever` on `PATH` (or set `CLEVER_BIN`)
- LLVM tools `opt`, `llc`, `llvm-ar` and `ld.lld` (for Linux shared libraries). The packager checks that each archive contains the compiled object. Use LLVM's archiver even when cross-compiling Linux libraries on macOS.
- Optional: `wasm-opt` (optimizes generated `.wasm` modules with `-O3`)

## Usage

Add an `ffi.toml` in a package directory (see [`crypto/pq/ffi.toml`](../../crypto/pq/ffi.toml)):

```toml
[ffi]
name = "pq"
prefix = "clv_pq"
version = "0.4.0"
entry = "src/api.clvr"
description = "Post-quantum cryptography (ML-KEM, ML-DSA, SLH-DSA) in pure CleverLang (zero C)"
wasm = true
```

Run:

```sh
python3 tools/ffi/ship.py crypto/pq
# or restrict targets:
python3 tools/ffi/ship.py crypto/pq --targets darwin-arm64,linux-x86_64
# or build every package with an ffi.toml:
python3 tools/ffi/ship.py --all
# Build smaller native libraries for baseline x86-64 in a separate directory
python3 tools/ffi/ship.py crypto/pq --targets linux-x86_64 --x86-cpu x86-64 --size --out dist-small
```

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

Each configured target gets a temporary copy of `clever.toml` and `src/`. Each setting must match exactly one single-line `const` with a literal `Bool` or decimal `U32` initializer in `src/tuning/*.clvr`. The optional `[tuning.allowed]` lists constrain those values. Unspecified settings retain their source defaults. Keep the exported ABI identical across profiles because the C and Rust declarations are generated once from the original entry.

Run `python3 -m unittest discover -s tools/ffi` from the repository root to test profile isolation, validation and archive handling.
