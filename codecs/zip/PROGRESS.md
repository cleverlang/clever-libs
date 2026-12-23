# lib-zip hill-climb (branch perf/c2-lib-zip)

State at 24 December 2026, 00:30. Extraction of small files is the one case still well behind
Blood and libdeflate; see the bottlenecks below.

Apple M5 Max, shared and heavily loaded (load average 160 to 400): trust cycles and
instructions, not ms. Minimum of 3 interleaved rounds, all columns from the same run except
creation. Clever 0.4.2, clang -O3. Corpora: tree = 1,535 source files (9.4 MB), photo = 4
images (11.5 MB), big = 7 Silesia files (68 MB), many = 16,000 tiny entries. Rivals: Blood
0.0.19 pkg/zip, libzip 1.11.4 on macOS zlib 1.2.12, libdeflate (Homebrew).

Extraction gives every decoder an output buffer of exactly the entry's size (z.c, -DEXACT).
Tables before 24 December gave ours alone a large buffer, which flattered it by about 10% on
tree; do not compare the two.

| case | baseline Mcyc / Mins | now Mcyc / Mins | gain | Blood Mcyc | libdeflate Mcyc |
|---|---:|---:|---:|---:|---:|
| extract, tree | 88.2 / 203 | 58.6 / 155 | 1.51x | 38.1 | 43.0 |
| extract, photo | 114.9 / 238 | 102.7 / 415 | 1.12x | 100.8 | 83.3 |
| extract, big | 409.7 / 1037 | 214.0 / 739 | 1.91x | 203.6 | 240.2 |
| list, many | 2.43 / 14.6 | 2.63 / 15.0 | 0.93x (the entry count check) | 5.40 | - |
| create L6, tree (earlier run) | 411.3 / 1055 | 304.1 / 1344 | 1.35x | 233.9 (its default level) | - |

libzip, earlier runs: extract tree 73.2, photo 87.5, big 339.1; create tree 599.5; list 86.96.
So: ahead of libzip on tree, big, listing and creation, behind it on photo; behind Blood on
every extraction and on creation, ahead of it on listing and memory.

Peak RSS, extract big: 46.0 MB (Blood 69.9, libzip 46.3). Extract tree: 5.0 MB (Blood 14.4).
Create tree: 15.2 MB (Blood 31.1).
Workspaces grew: 58,912 bytes to read (was 22,048), 1,239,296 to write (was 794,336).
miniz (3.1.0), single loaded run, baseline against it: extract tree 192 ms against 31.5,
create L6 tree 919 ms against 644, list many 32 ms against 0.72.

## Landed
- The DEFLATE codec and folded CRC-32 of media/png, imported from our own commit fd485f6
  (perf/0.4.3-deflate). Not new work of this lane. The later perf/zlib-turbo version was left
  out on purpose: its NOTICE says it adapts code of Blood, Rattle and Zstandard.
- Entries with general purpose bit 5 (patch data) are rejected: error 44, or 43 when only the
  local header has it. tests/fuzzdiff.py seed 1798022986 failed before this.

- Small blocks: a loop of their own (tableBlock), the header read with its state in registers,
  tables built by doubling, split steps near the output's start. Extract tree 73.1 -> 58.6 Mcyc
  against the previous commit (1.25x); photo and big unchanged within the noise.
- Fixed: an end record that counts fewer entries than the central directory holds was
  accepted, and the entries after the count were silently left out. Now error 52. The bug is
  older than this branch; tests/fuzzdiff.py seed 20261224 found the case of a count of 0.
  zipOpen steps over the headers to check, about 24 cycles an entry.

Tried and dropped, extract tree: two literals per table entry (0.86x), table loop up to 5,000
or 9,000 bytes of input (0.98x, 0.99x), step tables from 1,536 (0.92x), one cold branch for the
distance checks (0.98x).

## Verified
On the committed sources, every gate run on its own (not through tests/run.sh, which is
expected to stop at tests/unit/clever.lock): `clever prove` on all modules (results came from
the proof cache, Lean was not restarted), all tested laws, 27 exports @noabort(strict), 0 trap
sites in C and wasm, tests/unit surface, CRC / inflate / deflate against zlib, 112 differential
checks natively and under ASan/UBSan, wasm (86 checks, 2 modules), 0 unsafe. Fuzzing: 25,000
sanitizer runs on macOS and 70,000 on Linux x86-64 without a crash; 21,000 mutated archives
agree with Python (4 seeds of 5,000 on Linux, 1,000 on macOS).

## Next bottlenecks
1. Small-file extraction: 1.54x behind Blood, 1.36x behind libdeflate, 155 against 100
   Minstr. The last 296 (tableBlock) or 560 (fastBlock) output bytes of an entry go through
   slowBlock. Letting tableBlock run to the last 3 bytes gave 1.02x; not landed yet.
2. Photo extraction: 1.23x behind libdeflate, with 2.3x its instructions (literal-heavy blocks).
3. Creation of small entries: 1.3x behind Blood; time is in compress, writeBlocks, buildLengths.
4. Not measured: x86 timing (the lock on the Linux host was held by others), levels 1 and 9,
   creation of photo and big after the import.

Harness: codecs/zip/bench/ab (paths in ab.py are relative to a scratch layout).
