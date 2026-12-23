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
