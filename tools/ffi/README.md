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
- LLVM tools: `opt`, `llc`, `ar`, and `ld.lld` (for Linux shared libraries)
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
```

Outputs and SHA-256 checksums are written to `dist/<name>/manifest.json`.
