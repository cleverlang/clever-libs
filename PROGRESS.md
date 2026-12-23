# data/db hill-climb: progress

## Landed

- `dist/` regenerated with Clever 0.4.2. The committed files came from an older compiler, so
  the gate failed at its `dist/` step on the untouched tree.
- `tests/run.sh`: `--via-c` for the two ASan executables. 0.4.2 builds executables through LLVM
  directly and ignores the `CC` shim, so they came out uninstrumented (the gate's `nm` check caught it).

## Verification

A parallel copy of the quick gate (same commands as `tests/run.sh`) passed on this state: 47 laws
proven, 1 tested, 22 `@noabort(strict)` exports, 0 trap sites, 0 `unsafe`, oracle, power loss, core
fuzz, API and wasm, with the ASan/UBSan runs. `tests/run.sh` itself was not rerun after its edit;
`--full` (more seeds, mutants) was not run.

## Baseline numbers

No usable ones yet. A 3-round `off` run was made at load 60-70 on 18 cores; single workloads varied
by 10x or more, so it is not recorded as a baseline. Retired instructions, cycles and RSS were not
measured. The last archived comparison is BENCHMARKS.md (round2: 88 wins, 8 losses).

## Facts

- The package is a copy-on-write B+tree with a WAL, not an LSM tree: no memtable, SSTables, Bloom
  filter or compaction. The harness compares SQLite, redb and LMDB; not RocksDB or Blood `pkg/kv`.
- Archived losses: row cursor vs LMDB (0.74x-0.83x), `normal` sequential insert vs LMDB (0.52x),
  `full` one-record commit vs SQLite (0.96x, both wait on F_FULLFSYNC).
- Unprofiled candidates from reading the source: CRC32C is table slice-by-8 (`crc32c.clvr`), run on
  every log record and page; `curNext` redoes page lookup and cursor loads and stores per record;
  `putAtFinger` copies the key through a scratch page.
- Slowest gate parts under load: ASan API build 196 s, ASan crash run 167 s.

## Commands

    export CLEVER_BIN=.../speed043/clever-0.4.2/bin/clever CLEVERLANG=.../speed043/clever-0.4.2/lib
    bash bench/build.sh      # out/bench/cdbbench
    bash tests/run.sh        # the gate
