# Design

An embedded, transactional, ordered key-value store: a copy-on-write B+tree of 4 KiB slotted
pages, a logical write-ahead log, snapshots. Written in Clever without `unsafe`.

## Modules

| File | What |
|---|---|
| `src/bytes.clvr` | guarded loads and stores, copies, result codes |
| `src/crc32c.clvr` | CRC32C: the CPU's instruction where the build has it, else slice-by-8 |
| `src/page.clvr` | the slotted page: search, insert, remove, compact, validate |
| `src/pager.clvr` | the control block, the page cache (clock), page ids |
| `src/btree.clvr` | the B+tree: get, put, delete, cursors, the structure checker |
| `src/wal.clvr` | log records |
| `src/mvcc.clvr` | transactions, snapshots, checkpoints, the free-id scan |
| `src/laws.clvr` | the laws proven by the kernel |
| `src/api.clvr` | the core's C/wasm ABI |
| `src/device.clvr` | devices: `Fs` (real files) and `MemDev` (fault-injectable, in memory) |
| `src/db.clvr` | the device layer: page and log I/O, recovery, commit, the `Db` API |
| `src/host.clvr` | the C ABI of the database on files |

## The core does no I/O

The modules up to `api.clvr` are the **core**: a state machine over three buffers the caller
owns (control block, page cache, log buffer). It allocates nothing, calls nothing, recurses
nowhere, and has no trap site. An operation that needs something from a device answers
before it has changed anything:

| Answer | Meaning |
|---|---|
| `NEED_READ` | page `c[REQ_PID]` is not cached |
| `NEED_WRITE` | a dirty page must be written out to free a frame |
| `NEED_WAL` | the log buffer is full |

`db.clvr` does the transfer and calls again. A `put` or `delete` reserves every frame and page
id it could need (`roomForChange`) and reads every page it could touch (`btDelete` also the
siblings a merge could need) before its first write to a page. Frames an unfinished operation
has touched are stamped with its id, so the clock does not evict them and each retry gets
further.

Without a device (`mem_open`) every page stays cached and none of these answers occurs; that
is the WebAssembly build.

## Pages

The layout is at the top of `src/page.clvr`. Two points:

- **Heads.** A slot holds the key's offset, its length and its *head*: four key bytes after
  the prefix common to the whole page, big-endian and zero-padded. Comparing heads decides
  unless they are equal (laws `head_order`, `head_monotone`), so a binary search reads the
  slot array and usually one cell. The common prefix length can only shrink when a key is
  inserted at an end, and then the heads are recomputed.
- **Limits.** A key has at most 256 bytes, key and value together at most 1,000, so four
  cells always fit a page (`four_leaf_cells`, `four_inner_cells`) and both halves of a split
  always fit (`split_left_fits`, `split_right_fits`).

A page read from a device is accepted only if its CRC32C (seeded with its id), its id and its
whole shape are right: every cell inside the cell area, heads correct, keys strictly
increasing, the space accounted for to the byte.

## The tree

Separators are the shortest prefix that tells two leaves apart. An insertion at the right
edge splits off a new leaf instead of halving, so a sequential load fills its pages. A page
below a quarter full is merged with a sibling when both fit in one page, else the two are
evened out, if the parent has room for the new separator (a longer separator must not split
the parent during a delete; the page then stays small). An internal page refused that way can
end up with one child; a leaf that empties below such pages is unlinked together with them. No
leaf but a root leaf is ever empty.

## Transactions and snapshots

**A committed page is never changed.** The open transaction copies each page it changes to a
new id once (`shadow`); later changes hit the copy. So:

- a **snapshot** is a root id; it costs a table entry;
- **abort** drops the transaction's pages;
- **commit** switches the root.

Replaced pages wait in one of two queues until nobody can need them: every snapshot must be
at least as new as the transaction that replaced them, and, for pages the last checkpoint
holds, a later checkpoint must be complete. There is one writer and up to 16 snapshots.

## Durability

The log is logical: `BEGIN`, `PUT`, `DEL`, `COMMIT`, each with a CRC32C and a sequence
number. **The CRC is a chain**: each record's is seeded with the one before, and the first
with the checkpoint generation. A record is therefore valid only after exactly the records
before it. Left-overs of an aborted transaction or of an earlier log cannot follow new ones,
even when sizes and sequence numbers line up.

A **checkpoint** writes the dirty pages, syncs, writes the meta page of the next generation to
slot `generation & 1`, syncs. Nothing it writes overlaps the previous checkpoint, so a crash
anywhere leaves one complete. There is no torn-page problem and no page image in the log.

**Recovery** takes the newest valid meta page, walks the internal pages to find the free ids
(there is no free list on disk to corrupt), applies the log's committed transactions
through the same `btPut`/`btDelete`, drops the open one, and checkpoints. A crash inside
recovery changes nothing about the result.

| Level | Syncs | Survives |
|---|---|---|
| `SYNC_OFF` | never | a process crash |
| `SYNC_NORMAL` | at checkpoints | also a power loss, up to the last commits (a prefix stays) |
| `SYNC_FULL` | every commit, or every `group` commits | also a power loss, with every acknowledged commit (of synced groups) |

`Fs.sync` is `F_FULLFSYNC` on macOS and `fsync` elsewhere. After a failed write or sync the
handle refuses further writes until the database is opened again.

**Damage is refused, not guessed at.** A log of a later generation than every valid meta page
proves that a durable meta page was damaged, and opening fails (`E_CORRUPT`) rather than
falling back to an old state. A damaged byte in the log ends the log there: what was committed
before it stays. (A torn tail and a damaged record look the same, so commits behind a damaged
record are lost, as in other write-ahead logs.)

## What is proven

`src/laws.clvr`: 48 laws proven by the Clever kernel (46 over machine words by bit-blasting,
the LRAT certificate checked by a checker proven in Lean, and two by evaluation; `clever prove`
prints each) and 2 tested:

- **layout**: slots are disjoint, in bounds and apart from the cells before and after an
  insertion; cells hold what they claim; four cells fit; both halves of a split and of a
  redistribution fit; slot and table words round-trip; frames and the snapshot table are
  disjoint and in bounds;
- **order**: loading a key as a big-endian word orders as its bytes do; the order on
  zero-padded words with lengths is irreflexive, asymmetric, total and transitive; heads
  agree with it; a binary-search step stays in range and shrinks;
- **log**: record sizes are aligned, large enough, bounded and advance; sequence numbers
  increase, do not collide and have no gaps; the type and length word round-trips;
- **checkpoints**: consecutive generations use different slots; answers never collide with
  error codes;
- **CRC32C**: the bit step is linear and injective, the byte step injective, the byte step
  decomposes, all 2,048 table entries equal the definition, the RFC 3720 check value
  (on the table path), and the instruction's byte step is the definition. Tested, not proven:
  `crc_word_is_bytes` and `crc_hw_word` (the 8-byte steps, by table and by instruction, equal
  eight 1-byte steps).

The order laws are about models of keys up to eight bytes (`keyLess`, `lexLess8`), not about
`cmpBytes`; the split, redistribution and search laws are about the arithmetic of those loops. **They
are not a proof of the engine**: that a whole `put` keeps the tree right, or that recovery
gives a committed state, is tested (below), not proven.

Independently, every build checks that the 22 core exports are `@noabort(strict)`: no bounds,
overflow, division or shift check is left, no allocation, no stack check, no host call. It
rests on the trust base of the Clever compiler (`clever trust`). The device layer is ordinary
Clever code with run-time checks and is not part of that claim.

## What is tested

`tests/run.sh` (and `--full`):

- **Oracle** (`tests/cpp/oracle.cpp`): random puts, gets, deletes, scans, snapshots, aborts,
  checkpoints, reopenings (clean, and by dropping the handle) against `std::map`, every answer
  compared, eight configurations including 64-frame caches, plus two generators aimed at
  merges and page reuse near the right edge, and one that steps many open cursors between
  changes, evictions and the end of their snapshots. The structure checker verifies page shapes,
  levels, key bounds, and that every page id is exactly one of reachable, free or waiting.
- **Power loss** (`tests/cpp/crash.cpp`): a recording file system replaces
  `runtime/clever_io.c`. Crash images: the log cut at every byte; every byte of the log
  damaged; a crash after every device operation and inside every write; unsynced writes
  applied in random subsets and torn at sectors; crashes inside recovery; every byte of the
  database file damaged; the file cut; the device failing at every call; left-overs of aborted
  transactions. Each image must open to a committed state: at least everything acknowledged as
  durable, at most the one transaction in flight.
- **Mutants** (`tests/mutants.py`): 34 planted bugs, all noticed by these suites.
- **Damaged buffers** (`tests/c/core_fuzz.c`): the core on corrupted control blocks, pages and
  cursors, under ASan and UBSan.
- **The Clever API** (`tests/api`) in memory, on `MemDev` and on files; **Node** (`tests/wasm`).

Everything native also runs under ASan and UBSan.

## Limits

- One process, one thread, one writer. There is no file lock: two processes on one database
  destroy it.
- Keys up to 256 bytes, key and value together up to 1,000. There are no overflow pages.
- The page limit and the cache size are fixed when the database is opened (1 M pages = 4 GiB
  by default); the control block takes 72 bytes per possible page. The file does not shrink.
- Opening walks every internal page, and replays at most `ckptBytes` of log.
- A transaction's changed pages must fit the page limit; a snapshot that stays open keeps
  replaced pages alive.
- Crafted files: the core stays memory-safe on any bytes, but a file with valid checksums and
  a malicious tree can give wrong answers. Checksums are not authentication.
- Tested on macOS on arm64 only. Little-endian hosts only.
