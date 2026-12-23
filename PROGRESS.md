# lib-zip hill-climb (branch perf/c2-lib-zip)

Stopped early on a usage limit, 23 December 2026. One win landed; the sprint is not complete.

Apple M5 Max, shared and heavily loaded: trust cycles and instructions, not ms. Minimum of 3
interleaved rounds. Clever 0.4.2, clang -O3. Corpora: tree = 1,535 source files (9.4 MB),
photo = 4 images (11.5 MB), big = 7 Silesia files (68 MB), many = 16,000 tiny entries.
Rivals: Blood 0.0.19 pkg/zip, libzip 1.11.4 on macOS zlib 1.2.12, libdeflate (Homebrew).

| case | baseline Mcyc / Mins | now Mcyc / Mins | gain | Blood Mcyc | libzip Mcyc | libdeflate Mcyc |
|---|---:|---:|---:|---:|---:|---:|
| list, many | 2.08 / 15.8 | 2.32 / 14.5 | 0.90x (noisy; fewer instructions) | 6.87 | 86.96 | - |
| extract, tree | 79.4 / 191 | 67.2 / 179 | 1.18x | 38.6 | 73.2 | 42.4 |
| extract, photo | 110.3 / 233 | 101.2 / 417 | 1.09x | 99.3 | 87.5 | 83.2 |
| extract, big | 360.2 / 954 | 194.0 / 730 | 1.86x | 189.6 | 339.1 | 233.4 |
| create L6, tree | 411.3 / 1055 | 304.1 / 1344 | 1.35x | 233.9 (its default level) | 599.5 | - |

Peak RSS, extract big: 46.0 MB (Blood 69.9, libzip 46.3). Create tree: 15.2 MB (Blood 31.0).
Workspaces grew: 58,912 bytes to read (was 22,048), 1,239,296 to write (was 794,336).
miniz (3.1.0), single loaded run, baseline against it: extract tree 192 ms against 31.5,
create L6 tree 919 ms against 644, list many 32 ms against 0.72.

## Landed
- The DEFLATE codec and folded CRC-32 of media/png, imported from our own commit fd485f6
  (perf/0.4.3-deflate). Not new work of this lane. The later perf/zlib-turbo version was left
  out on purpose: its NOTICE says it adapts code of Blood, Rattle and Zstandard.
- Entries with general purpose bit 5 (patch data) are rejected: error 44, or 43 when only the
  local header has it. tests/fuzzdiff.py seed 1798022986 failed before this.

## Verified
CRC, inflate and deflate against zlib; 110 differential checks; 25,000 ASan/UBSan fuzz runs;
2,000 mutated archives against Python; 27 exports @noabort(strict); wasm, 86 checks; 0 unsafe.
Not seen to finish: `clever prove` and the 20,000-run law tests for laws, match, parse, zipread
and zipwrite; tools/sites.py; tests/unit; the ASan pass of tests/diff.py. fd485f6 says
clever.lock is not accepted, so a full tests/run.sh is expected to stop there.

## Next bottlenecks
1. Small-entry extraction (tree): 1.7x behind Blood. Under 3 KB of input left, fastBlock
   decodes one symbol a turn. Lowering that limit to 1024 or 256 is slower (69.4, 78.6 Mcyc),
   so it needs its own loop, and cheaper readDynamic and buildTable.
2. Photo extraction: 1.2x behind libdeflate, with 2.3x its instructions (literal-heavy blocks).
3. Creation of small entries: 1.3x behind Blood; time is in compress, writeBlocks, buildLengths.
4. Not measured: Linux/AVX2, levels 1 and 9, creation of photo and big after the import.

Harness: codecs/zip/bench/ab (paths in ab.py are relative to a scratch layout).
