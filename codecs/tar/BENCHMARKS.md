# clever-tar Benchmarks

Paired, alternating, output-verified head-to-head benchmarks of **clever-tar** against **libarchive 3.8.11** and **Rust `tar` 0.4.46**, plus **WebAssembly direct vs LLVM SIMD128** under `node --no-maglev`.

## Environment & Fairness

- **Hardware**: Apple Silicon (ARM64, macOS), single-threaded, run exclusively under the host lock (`tools/heavy.sh`).
- **Compiler flags**:
  - `clever-tar` (`dist/clever_tar.c`): `clang -O3 -mcpu=native`
  - `libarchive 3.8.11`: Homebrew ARM64 `-O3` (`archive_read_support_format_tar` / `archive_write_set_format_ustar` exclusively — no compression/format auto-detection overhead!)
  - Rust `tar 0.4.46` (`bench/rust/`): `RUSTFLAGS="-C target-cpu=native"`, `opt-level = 3`, `lto = true`, `codegen-units = 1`, `panic = "abort"`
  - WebAssembly (`dist/clever_tar.wasm` direct & `dist/clever_tar.llvm.wasm` LLVM `-O3` SIMD128): Node.js v24.14.1 with `--no-maglev`.
- **Methodology**:
  - **11 paired alternating rounds** (reversing competitor execution order on odd rounds) with warmup before timing; medians reported.
  - **Byte-exact verification BEFORE timing**: for every read workload, all implementations must produce identical `(entries, files, dirs, links, data_bytes, path_bytes)` AND an identical **64-bit FNV-1a digest** over every entry's `(typeflag, mode & 07777, size, path_bytes, link_bytes)`. For the write workload, all three generated tar archives are parsed back and verified to produce the identical metadata digest.
  - **Strict OCI security checks ON during benchmarks**: `clever-tar` runs with `CLEVER_TAR_F_STRICT` enabled throughout — performing 512-byte header checksum verification, SIMD path-confinement validation (rejecting leading `/`, `..`, `\`, drive prefixes, NULs), symlink depth-tracking confinement, hardlink confinement, and PAX/USTAR anti-smuggling checks on every entry. Neither `libarchive` nor Rust `tar` performs path/symlink confinement during in-memory header iteration, so `clever-tar` does strictly *more* validation work per entry.

## Native Results (11 Paired Rounds)

Raw log: [`bench/results/native-11r.txt`](bench/results/native-11r.txt).

| Workload | Archive Size | Entries | Clever (`scan_all`) | Clever (`next` stream) | `libarchive 3.8.11` | Rust `tar 0.4.46` | Clever vs `libarchive` | Clever vs Rust `tar` |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| `10k-small-files` | 9.8 MB | 10,000 | **741.0 us** (13.8 GB/s) | **747.4 us** | 3,490.5 us | 3,929.1 us | **4.71x** (4.67x strm) | **5.30x** (5.26x strm) |
| `mixed-repo-tree` | 10.3 MB | 3,000 | **289.7 us** (37.3 GB/s) | **289.4 us** | 1,297.7 us | 1,589.5 us | **4.48x** (4.48x strm) | **5.49x** (5.49x strm) |
| `large-blobs-64m` | 64.0 MB | 64 | **3.0 us** | **3.0 us** | 21.0 us | 992.9 us\* | **6.91x** (6.96x strm) | **326.6x**\* |
| `write-5k-files` | 4.9 MB | 5,000 | **350.4 us** (14.6 GB/s) | — | 764.0 us | 1,092.2 us | **2.18x** | **3.12x** |

**Summary**: **8 wins, 0 ties, 0 losses** across all 4 workloads against both `libarchive 3.8.11` and Rust `tar 0.4.46`.

### Honest Caveats

- \*On `large-blobs-64m`, Rust `tar::Archive::entries()` skips payloads over `Cursor<&[u8]>` via `std::io::Read` streaming rather than seeking directly, whereas both `clever-tar` and `libarchive` (`archive_read_open_memory` + `archive_read_data_skip`) jump directly past padded payloads in memory. The `6.91x` ratio against `libarchive` is the true apples-to-apples header+skip comparison on `large-blobs-64m`.
- `clever-tar` operates directly on in-memory slices with zero heap allocation and caller-owned scratch buffers; `libarchive` allocates/reuses internal `archive_entry` / `archive_mstring` objects and locale/iconv state, and Rust `tar` copies each 512-byte header through `Read::read_exact` and allocates `Cow` paths when prefix/PAX synthesis is needed.

## WebAssembly Results (`node --no-maglev`, 11 Paired Rounds)

Raw log: [`bench/results/wasm-11r.txt`](bench/results/wasm-11r.txt). Both modules have **0 trap sites** (`tools/sites.py`) and **0 reachable trap checks** (`tools/wasm_traps.py`).

| Workload | Archive Size | Entries | Wasm direct (47 KB) | Wasm LLVM SIMD128 (38 KB) | direct / LLVM | LLVM Throughput |
|---|---:|---:|---:|---:|---:|---:|
| `scan-10k-small` | 9.8 MB | 10,000 | **951.7 us** | **799.5 us** | 1.19x | **12.81 GB/s** |
| `scan-2k-mixed-pax` | 2.4 MB | 2,000 | **217.0 us** | **189.9 us** | 1.14x | **13.19 GB/s** |

Notable result: on `scan-10k-small` (10,000 container files, 9.8 MB), **clever-tar running inside WebAssembly (`node --no-maglev`) at 799.5 us is 4.37x faster than native C `libarchive 3.8.11` (3,490.5 us) and 4.91x faster than native Rust `tar 0.4.46` (3,929.1 us)** — and even the verified direct Wasm emitter (951.7 us) is 3.67x faster than native `libarchive`.

## Reproducing

```sh
./bench/run.sh 11
```
