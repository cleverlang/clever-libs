# lib-tar speed log (branch `perf/c2-lib-tar`)

Primary signal: retired instructions and cycles per entry, in-process `proc_pid_rusage`, M5 Max, clang 23 `-O3 -mcpu=native`,
A/B interleaved on a shared machine. ns/entry is the best of 60 rounds. `scan` includes the serial FNV-1a digest, `next` does not.
Every landed change passed the whole gate (`tests/run.sh` steps) and a word-for-word old-vs-new differential
(240,000 archives x 3 flag sets: return codes, entries, state, scratch, written bytes; ASan + UBSan).

## Log

0. **Gate repair.** Clever 0.4.2 refuses a host `Bool` under `@noabort(strict)`; `clever_tar_parse_number` takes `allowNeg` as a byte
   (header type `bool` -> `uint8_t`). `tools/heavy.sh` runs directly when the host lock script is absent.
1. **Plain-header fast path.** Profile: `validateDotDotOnly` (byte loop run for every name with a `.`) first, then checksum, then
   bounds guards. Now one 64-lane number-format check, a 3-op/16 B fused block sum and a 64-lane name scan where only two adjacent
   dots need the component check; anything else falls to the unchanged general path, which owns every rejection.
   10k-small-files `next` 1529 -> 446 ins/entry (72.8 -> 25.5 ns); `scan_all` 1998 -> 917 ins (127 -> 69 ns).
2. **16-lane kernels.** Change 1 made the *direct* Wasm module slower (7.4 -> 23 ms on scan-10k-small): that emitter scalarizes
   64-lane vectors. The same kernels on 16 lanes fix it (1.06-1.44 ms, original module 3.5-4.3 ms in the same paired run; LLVM
   module 0.97-1.11 ms) and are faster natively too. Wasm timings vary with engine tier-up.
3. **Path checks and short copies.** `validatePathSlice` looks for two adjacent dots in its single pass, so the byte loop runs only
   for real suspects; plain symlink targets (leading `../` steps, then no `..`) are decided from counts; copy and zero tails are one
   overlapping store; a header with no link or prefix is summed over its first 160 bytes only.
   write 1705 -> 1268 ins/entry (111 -> 76 ns); mixed-repo-tree `next` 1268 -> 871 ins (83 -> 61 ns).

4. **Writer.** Payloads and pads of 256 B and more are one `copyFrom`/`fill`; header numbers go into one 512-byte block slice, so the
   bounds guards fold; octal digits are split 12/6/3 bits at a time instead of digit by digit (laws `encode_octal8_exact`,
   `octal8_roundtrip`). write 1268 -> 791 ins/entry (73-80 -> 45.6 ns); output bytes identical.

5. **Links, prefix paths, PAX, exact subslices.** Links and prefix-split paths join the one-pass path (strict rules; what fails goes
   to the general path); the general path decodes plain numbers directly; copy, NUL scan and path scan run on slices of exactly their
   length, so the loop condition is the bounds proof. Instructions by kind (mixed archive): symlink 1288 -> 775, hardlink 1139 -> 586,
   prefix 1655 -> 878, prefix + PAX uid 2284 -> 1883, file 445 -> 468 (the extra branches). `next` on mixed 875 -> 665 ins (57 -> 46 ns);
   write 791 -> 695 ins (45.6 -> 41.8 ns).

6. **Index in place, zero fill on exact slices, one-reduction dot check.** `index_all` 512 -> 437 ins/entry (entries are written
   straight to their slot), write 699 -> 674, `next` 440 -> 432.

   Ruled out: all six numbers in four vectors (440 -> 436 ins, time flat, and the prover has no vector laws); a separate general
   function, plain or `@cold` (+20 ins/entry: the call costs more than the frame it saves).

   Ruled out: splitting FNV-1a into a low-byte chain plus a power sum (3 dependent adds/xors instead of xor + multiply) is 40% *slower*
   on M5; the digest is at its latency floor.

## Baseline vs current (native, M5 Max)

| Workload | Baseline ins/entry | Current | Baseline ns/entry | Best measured now |
|---|---:|---:|---:|---:|
| 10k-small-files, `next` | 1529 | 432 | 73 | 20-23 |
| mixed-repo-tree, `next` | 1898 | 662 | 91-98 | 44-47 |
| 10k-small-files, `index_all` | 1609 | 437 | 75 | 23-28 |
| write-5k-files | 2043 | 674 | 125-135 | 39-41 |

ns/entry drifted with other agents' load (load average 100-300 late in the session); instructions are the reliable column.
Wasm, minimum time after change 4: scan-10k-small direct 1879 -> 1002 us, LLVM 1581 -> 960 us.

## Rivals (Zen 5, pinned; full tables in `codecs/tar/BENCHMARKS.md`)

- Blood 0.0.19 `pkg/tar` reader: 2.5-2.9x faster than its unchecked mode, 3.8-5.5x than its checking mode (which also tracks names).
- GNU tar 1.35 `-tf`, whole process: about 7x on small, 3.2-3.5x on mixed. RSS is worse: 11.7 MB (whole file mapped) vs 2.3 MB.
- libarchive: 3.9-4.9x reading, 5.2-5.7x writing. Rust tar: 5.7-6.6x reading, 7.1-8.0x writing.

## Open

- No Blood *writer* comparison yet, and no extract/pack comparison with GNU tar.
- `bench/results/*.txt` are the old M5 logs: a rerun at load 275 gave meaningless medians and was discarded. Rerun on a quiet machine.
- Entries with their own PAX header are the most expensive kind left (about 1880 ins).
- A chunked reader or windowed mapping would be needed to match GNU tar's RSS.
