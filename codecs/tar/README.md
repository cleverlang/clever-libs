# clever-tar

Formally verified, memory-safe, zero-allocation **OCI/Container Archive & POSIX.1-2001 PAX / POSIX.1-1988 USTAR / GNU Tar** parser, validator, and writer in standalone [Clever](../cleverlang) with native libraries (direct LLVM), a C header and WebAssembly outputs:

- **Full Tar Format Support**: POSIX.1-2001 PAX (`x` per-entry & `g` global extended headers), POSIX.1-1988 USTAR (including `prefix + "/" + name` synthesis), GNU LongName/LongLink (`L`/`K`), GNU base-256 positive & negative binary numeric fields, and legacy V7 archives (optional signed-checksum compatibility flag).
- **Strict OCI Path-Confinement & Anti-Smuggling Validation**: rejects absolute paths, Windows drive prefixes and backslashes (strict mode), `..` path traversal (including across USTAR `prefix + name` boundaries), embedded NUL bytes, symlink depth-tracking root escapes, hardlink escapes, header checksum forgery (including base-256 checksums and trailing field garbage), PAX/USTAR conflicting non-zero sizes, duplicate PAX keys, simultaneous PAX `'x'` + GNU `'L'`/`'K'` smuggling, non-zero payload sizes on directories/links/devices, and dangling metadata headers.
- **Zero-Allocation Streaming Reader, Batch Scanner & Auto-PAX Writer**: zero-copy path/payload slices for plain USTAR, PAX, and GNU entries; SIMD dual-accumulator 512-byte header checksum; SWAR branchless 8-digit octal codec; SIMD 64-byte header zeroing and payload copy.

## Guarantees

- **100% `@noabort(strict)`, 0 `unsafe`, 0 trap sites on BOTH C and WebAssembly.** All 13 exported functions are proven `@noabort(strict)` (`tests/noabort.expect`) under `CLEVER_TV=strict`: no bounds, overflow, shift, division, or loop-termination traps, zero recursion, and zero heap allocation. `tools/sites.py` reports **0 trap sites** on both C and Wasm targets; `out/dist/clever_tar.c` contains **0 `__builtin_trap`** instructions; `tools/wasm_traps.py` confirms **0 reachable trap checks** in both `out/dist/clever_tar.wasm` (verified direct emitter, 47 KB) and `out/dist/clever_tar.llvm.wasm` (LLVM SIMD128, 38 KB).
- **Formal Lean 4 + Clever Kernel Proofs (0 `sorry`, 0 `axiom`, 0 `admit`, 0 `native_decide`).**
  - **69 audited standalone Lean 4 (`v4.34.0`) kernel theorems** in `proofs/` verified by `TarProofs/Audit.lean` (`Lean.collectAxioms`):
    - `TarProofs/Checksum.lean` (16 theorems): exact 512-byte header signed/unsigned equivalence `signedSum = unsignedSum - 256 * highBitCount`, `signedSum ≡ unsignedSum (mod 256)`, checksum-field `[148..156)` invariance, exact bounds `[256, 128776]` / `[-64256, 64264]`, SIMD `U16` lane non-overflow.
    - `TarProofs/Numbers.lean` (14 theorems): exact octal encoding/parsing roundtrip `parseOctal(encodeOctal(v, w)) = some v`, field capacity bounds (`< 2^18`, `< 2^21`, `< 2^33`), SWAR octal predicate `(c & 0xF8) == 0x30`, base-256 positive & negative non-overflow bounds, tight PAX decimal overflow guard.
    - `TarProofs/PaxFraming.lean` (12 theorems): exact 2-step `paxRecordTotalLen` fixed-point law (`total = decLen(total) + 1 + keyLen + 1 + valLen + 1`), minimum record length `>= 5`, exact encoded byte length & `\n` termination, strict cursor progress.
    - `TarProofs/PathConfinement.lean` (12 theorems): soundness of `isConfinedPath` (non-empty, not starting with `/`, no NUL, no `\`, no `..` component), SIMD fast-path soundness, USTAR `prefix + "/" + name` confinement soundness, and symlink depth-tracking soundness (every target prefix stays at depth `>= 0`).
    - `TarProofs/Padding.lean` (15 theorems): 512-byte alignment, tightness (`n <= paddedSize(n) < n + 512`), idempotence, monotonicity, archive total wire alignment, and entry header+payload+pad slicing roundtrip.
  - **15 Clever kernel laws** (`src/laws.clvr`, SAT-certified `proof by bv` & `proof by decide`) proving error-code bijection, 512-byte padding laws, bit-exact equivalence of the SWAR 8-digit octal decoder `decodeOctal8` against scalar Horner evaluation, signed-byte delta identity, and little-endian magic constants.
- **ASan/UBSan Differential Fuzzing & Interop Verification.**
  - **67/67 unit, spec, interop & anti-smuggling tests** pass at `-O3 -mcpu=native` and `-O1 -fsanitize=address,undefined`.
  - **255,000-archive ASan/UBSan differential fuzzing** (`tests/c/fuzz_diff.c`): 5,000/5,000 randomized valid USTAR/PAX/GNU archives match **byte-for-byte** (counts + 64-bit metadata digest) against both `libarchive 3.8.11` and Rust `tar 0.4.46`, plus 250,000 mutated/adversarial archives with 0 crashes, 0 ASan/UBSan errors, and 0 confinement violations.
  - **WebAssembly verification** (`node --no-maglev tests/wasm/test_wasm.mjs`) passes 29/29 checks on both `out/dist/clever_tar.wasm` and `out/dist/clever_tar.llvm.wasm`.

## Performance Highlights (Apple Silicon, `-O3 -mcpu=native`, 11 Paired Rounds)

**8 wins, 0 ties, 0 losses** across all workloads against both `libarchive 3.8.11` and Rust `tar 0.4.46`, with full strict OCI confinement checks enabled (full methodology, caveats, and Wasm results in [`BENCHMARKS.md`](BENCHMARKS.md)):

| Workload | Clever | vs `libarchive 3.8.11` | vs Rust `tar 0.4.46` |
|---|---:|---:|---:|
| `10k-small-files` (9.8 MB, 10k entries) | **741.0 us** (13.8 GB/s) | **4.71x** | **5.30x** |
| `mixed-repo-tree` (10.3 MB, USTAR/PAX/links) | **289.7 us** (37.3 GB/s) | **4.48x** | **5.49x** |
| `large-blobs-64m` (64 MB, 64 blobs) | **3.0 us** | **6.91x** | **326.6x**\* |
| `write-5k-files` (4.9 MB, 5k entries) | **350.4 us** (14.6 GB/s) | **2.18x** | **3.12x** |
| Wasm LLVM `scan-10k-small` (`--no-maglev`) | **799.5 us** (12.8 GB/s) | **4.37x** (vs native!) | **4.91x** (vs native!) |

## Use from C

Include [`include/clever_tar.h`](include/clever_tar.h) and link the library that
`python3 tools/ffi/ship.py codecs/tar` (from the repository root) builds straight from LLVM IR. Every buffer is the caller's (stack or static):

```c
#include "clever_tar.h"

uint64_t state[CLEVER_TAR_STATE_WORDS], entry[CLEVER_TAR_ENTRY_WORDS];
uint8_t scratch[4096];

clever_tar_reader_init(state, CLEVER_TAR_STATE_WORDS, CLEVER_TAR_F_STRICT);
uint64_t r;
while ((r = clever_tar_next(state, 24, buf, buf_len, entry, 16, scratch, sizeof(scratch))) == 1) {
  const uint8_t *path = (entry[CLEVER_TAR_E_FLAGS] & CLEVER_TAR_EF_PATH_IN_SCRATCH)
                        ? (scratch + entry[CLEVER_TAR_E_PATH_OFF])
                        : (buf + entry[CLEVER_TAR_E_PATH_OFF]);
  uint64_t path_len = entry[CLEVER_TAR_E_PATH_LEN];
  const uint8_t *payload = buf + entry[CLEVER_TAR_E_DATA_OFF];
  uint64_t payload_len = entry[CLEVER_TAR_E_SIZE];
  /* All paths, symlinks, hardlinks, checksums, and PAX/USTAR headers are strictly validated. */
}
if (clever_tar_is_error(r)) {
  uint64_t err = clever_tar_error_code(r); /* CLEVER_TAR_ERR_* */
}
```

## Layout

| Path | Description |
|---|---|
| `src/constants.clvr`, `src/abi.h` | Format constants, error codes, guarded zero-trap loads/stores, 64 B SIMD zero/copy |
| `src/checksum.clvr` | Dual-accumulator SIMD 512-byte header checksum & early-exit zero-block detector |
| `src/numbers.clvr` | Branchless SWAR octal reader/writer, GNU base-256 signed/unsigned decoder, PAX decimal codec |
| `src/path.clvr` | SIMD strict OCI path-confinement validator + symlink depth-tracking & hardlink validation |
| `src/pax.clvr` | POSIX.1-2001 PAX `len key=value\n` parser & writer (`x`/`g` extended headers) |
| `src/parser.clvr` | Streaming cursor (`tarNext`), whole-archive scanner (`tarScanAll`), indexer (`tarIndexAll`) |
| `src/writer.clvr` | POSIX.1-1988 USTAR + automatic prefix-split + automatic PAX `'x'` archive writer |
| `src/laws.clvr`, `src/api.clvr` | 15 Clever kernel `proof by bv`/`decide` laws and 13 `@noabort(strict)` exports |
| `proofs/` | Standalone Lean 4 (`v4.34.0`) proof suite (69 audited theorems + `TarProofs/Audit.lean`) |
| `include/` | The C header, `clever_tar.h` (`tools/dist.sh` also builds C and Wasm into the ignored `out/dist/`) |
| `tests/` | Full verification gate (`tests/run.sh`), C tests (`test_tar.c`), 255k ASan/UBSan fuzzer (`fuzz_diff.c`), Wasm tests |
| `bench/` | Paired 11-round native & Wasm benchmarks (`bench/run.sh`), Rust `tar` staticlib (`bench/rust/`), raw logs |

## Verification & Benchmarks

```sh
./tests/run.sh      # Full gate: 69 Lean theorems, 15 Clever laws, @noabort(strict), 0 traps, 255k ASan/UBSan fuzz, Wasm
./bench/run.sh 11   # 11-round paired native & WebAssembly benchmarks
```
