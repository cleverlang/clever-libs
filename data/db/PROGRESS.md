# data/db hill-climb: progress

`data/db` is a copy-on-write B+tree with a WAL, not an LSM tree: no memtable, SSTables, Bloom filter
or compaction. The harness has SQLite, redb and LMDB; **RocksDB and Blood `pkg/kv` were not measured.**

## Results: retired instructions and cycles per operation

Apple M5 Max, Clever 0.4.2, `clang -O3 -mcpu=native`, 100k records of 16 + 100 bytes, the least of
6 repetitions, base (a35d095) and new alternating. Host load was 30 to 90 on 18 cores: instructions
are steady to about 1% (`off` random insert and commit to about 5%), cycles are not.

| tier | operation | instr base | instr new | fewer | cycles base | cycles new |
|---|---|--:|--:|--:|--:|--:|
| memory | sequential insert | 767 | 720 | 1.07x | 98 | 103 |
| memory | random insert | 6,512 | 2,750 | 2.37x | 2,074 | 1,812 |
| memory | point lookup | 935 | 861 | 1.09x | 716 | 559 |
| memory | batch scan, per record | 64 | 56 | 1.14x | 30 | 27 |
| memory | row scan, per record | 141 | 104 | 1.36x | 37 | 33 |
| memory | one-record commit | 18,617 | 5,169 | 3.60x | 3,696 | 3,645 |
| off | sequential insert | 2,526 | 1,486 | 1.70x | 625 | 267 |
| off | checkpoint, per record | 66 | 30 | 2.22x | 23 | 10 |
| off | random insert | 11,633 | 5,978 | 1.95x | 3,865 | 2,292 |
| off | point lookup | 935 | 861 | 1.09x | 788 | 566 |
| off | batch scan, per record | 64 | 56 | 1.14x | 27 | 25 |
| off | row scan, per record | 141 | 104 | 1.36x | 35 | 30 |
| off | one-record commit | 40,095 | 22,185 | 1.81x | 10,587 | 8,176 |

Peak RSS unchanged: 300.7 MB (the 256 MiB cache is allocated up front).

## Wall time against LMDB (`off`, 12 paired rounds, load 34 to 45: indicative only)

LMDB time / clever-db time, median; above 1 clever-db is ahead.

| workload | base | new |
|---|--:|--:|
| sequential insert | 1.16 | 1.25 |
| random insert | 1.81 | 1.84 |
| point lookup | 2.15 | 2.24 |
| batch scan 1,000 / 10,000 | 1.02 / 1.03 | 1.00 / 1.08 |
| **row scan 1,000 / 10,000** | 0.62 / 0.64 | **0.62 / 0.67, still a loss** |
| mixed 90/10 | 5.08 | 5.47 |
| one-record commit | 9.83 | 10.03 |

In wall time most differences between base and new are within the noise of this host.
BENCHMARKS.md is still the archived round2; it needs `bench/run.sh` on a quiet machine.

## What changed

- `copyPage` (13% of the memory profile): one bounds and overlap check and a block copy, was a check per 16 bytes.
- CRC32C of records and pages (12% of the `off` profile): the CPU's instruction where the build has it
  (`aesHardware()`), else the table as before (wasm, plain x86-64).
- Page search (the top hotspot): an exact match no longer looks at the first cell for the common
  prefix; comparisons end with one overlapping word, not byte by byte.
- Row cursor: remembers its leaf, valid while one counter (`C_EPOCH`) stands; slow paths out of line.
- `lcp` and `copyDown`: no byte tails for keys of 8 bytes or more and for disjoint ranges.

## Verification

- 48 laws proven, 2 tested (`crc_word_is_bytes` as before, `crc_hw_word` new), 22 exports
  `@noabort(strict)`, 0 trap sites, 0 `unsafe`. No existing law was changed.
- Full gate: proofs, dist, native oracle and crash, API and wasm on the Mac; ASan/UBSan suites, the
  8 oracle seeds, 6 crash seeds and 100,000 damaged states on x86-64 Linux, with and without the CRC instruction.
- New oracle generator with many open cursors; 34 mutants (4 new), all killed. The other 30 ran
  before the last small change (`lcp`, `copyDown`).
- Run through a parallel script with the commands of `tests/run.sh`, not `tests/run.sh` itself.

## Tried or left

- `normal` sequential insert vs LMDB (archived 0.52x) and `full` one-record commit vs SQLite (0.96x)
  wait on `F_FULLFSYNC`; fewer syncs would change the durability protocol, so that was left alone.
- Next: per-row memory accesses of the row cursor; the page copy of copy-on-write (now the top cost
  of small commits, with `pwrite`); page search on inner pages.
