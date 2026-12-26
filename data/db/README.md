# clever-db

An embedded, transactional, ordered key-value store written in [Clever](../cleverlang) with no
`unsafe`: a copy-on-write B+tree of 4 KiB slotted pages, a write-ahead log with chained CRC32C,
crash recovery, snapshots, range scans. It compiles to C and, in memory, to WebAssembly.

**What is verified, exactly:**

- **The core cannot trap.** All 22 exports of the core (pages, tree, log records, transactions)
  are `@noabort(strict)`, checked on every build: no bounds, overflow, division or shift check
  is left, no allocation, no recursion, no host call. 0 trap sites in
  `out/dist/clever_db_core.c`, 0 `unreachable` and 0 imports in `out/dist/clever_db_core.wasm`.
  (The string `__builtin_trap` occurs once in the C file, in the compiler's ABI comment.)
- **48 laws proven** by the Clever kernel: about functions the engine calls (page layout, slots,
  log framing, sequence numbers, CRC32C), and about models of its arithmetic (key order up to
  eight bytes, the bounds of splits and searches). Two more are tested only.
- **Everything else is tested, not proven**: that a whole operation keeps the tree right and that
  recovery is correct. See below. This is not a proof of the database.

## Tests

| Suite | What |
|---|---|
| oracle | 8 seeds of 740,000 operations against `std::map`, every answer compared |
| power loss | 6 seeds, over 100,000 crash images each: 0 committed transactions lost, 0 uncommitted leaked, 0 wrong answers |
| mutants | 34 planted bugs, all noticed |
| damaged buffers | 100,000 corrupted states of the core under ASan and UBSan |
| Clever API | in memory, on the fault-injectable device, on files |
| WebAssembly | 600 transactions in Node against a JavaScript `Map` |

Oracle, power loss and API also run under ASan and UBSan. `tests/run.sh` runs the gate,
`tests/run.sh --full` everything in the table.

## Benchmarks

88 wins, 0 ties, 8 losses against SQLite 3.54.1 (WAL), redb 5.0.0 and LMDB 1.0.3, one verdict per
tier, workload and opponent; every one is in [BENCHMARKS.md](BENCHMARKS.md), generated from the raw
logs in `bench/results`. Without workloads 4c and 4d (the same scans through clever-db's row cursor)
it is 72 wins, 0 ties, 2 losses. Apple M5 Max, 100,000 records of 16 + 100 bytes.

- Against redb: 35 wins. Against SQLite: 34 wins, 1 loss (durable one-record commits, 0.96x: both
  wait for the same `F_FULLFSYNC`).
- Against LMDB: 19 wins, 7 losses. LMDB's row cursor is faster than clever-db's in every tier
  (0.74x to 0.83x; clever-db's batch cursor is ahead, 1.16x to 1.29x), and it loads sequential data
  nearly twice as fast in the `normal` tier, where its settings promise less.
- **`synchronous=NORMAL` does not sync at every commit** in SQLite's WAL mode, so the `normal` tier
  compares unsynced commits; the `full` tier syncs every commit with the same primitive in every
  engine, counted in an audit.
- clever-db has one thread and one writer, and lacks features the others pay for. The host was
  not quiet throughout; the load is recorded.

## Use

From Clever (`src/db.clvr`; a device is `Fs` or `MemDev`):

```
var db = dbOpen(fs, b"data", defaultOptions())!!     // data.db, data.wal
db.beginWrite(fs)!!
db.put(fs, b"key", b"value")!!
db.commit(fs)!!
val snap = db.beginRead()!!
val v = db.get(fs, snap, b"key")!!                   // Bytes?
var s = db.scan(fs, snap, b"a", b"m")!!
while (db.next(fs, s)!!) { .. s.key, s.value .. }
db.endRead(snap)!!
db.checkpoint(fs)!!
db.close(fs)!!
```

From C: the core library `python3 tools/ffi/ship.py data/db` builds, with `include/clever_db_core.h`; or, after
`tools/dist.sh`, `out/dist/clever_db.c` with Clever's `runtime/clever_io.c` (files), or `out/dist/clever_db_core.c`
alone (in memory, or with your own device layer). In WebAssembly: `out/dist/clever_db_core.wasm`, no imports; see
`tests/wasm/smoke.mjs`.

Durability levels, formats, what is and is not proven, and the **limits** (keys up to 256 bytes, key plus
value up to 1,000, one process, one thread, no file lock): [docs/DESIGN.md](docs/DESIGN.md).

## Build

`tools/dist.sh` regenerates `include/` and builds the C and Wasm into the ignored `out/dist/`, `bench/run.sh NAME` runs the benchmarks. They need a Clever compiler
(`CLEVER_BIN`, or `../cleverlang/.lake/build/bin/clever`), clang, Node and `wasm2wat`; the benchmarks also
Rust and Homebrew's SQLite and LMDB.
