# Design

A Zstandard (RFC 8878) decoder and encoder written in Clever. This document covers how the
code is laid out, how decoding stays total on untrusted input, what is proven and what is
only tested, and which RFC 8878 rules the decoder checks exactly.

## Modules

| File | What |
|---|---|
| `zstd/errors.clvr` | results and errors: libzstd's codes, encoded as `(size_t)-code` (`isError` is `ZSTD_isError`) |
| `zstd/xxhash64.clvr` | XXH64 (the content checksum) |
| `zstd/bitstream.clvr` | the backward bit reader (RFC §4.1), `highbit`, header field reads |
| `zstd/bitwriter.clvr` | the forward bit writer of the encoder |
| `zstd/fse.clvr` | FSE table descriptions (§4.1.1), decoding tables, predefined tables, Huffman weights |
| `zstd/fse_enc.clvr` | normalization, table descriptions and encoding tables for the encoder |
| `zstd/huffman.clvr` | Huffman tree descriptions (§4.2.1), the decoding table, 1 and 4 streams |
| `zstd/huf_enc.clvr` | code lengths (at most 11, completed), canonical codes, weights, streams, the literals section |
| `zstd/literals.clvr` | the literals section (§3.1.1.3.1) |
| `zstd/sequences.clvr` | the sequences section (§3.1.1.3.2): tables, decoding and execution |
| `zstd/frame.clvr` | frames and blocks (§3.1), skippable and multiple frames |
| `zstd/block_enc.clvr` | the encoder's sequences section and blocks |
| `zstd/compress.clvr` | the level table, the two match finders, frames |
| `zstd/workspace.clvr`, `zstd/enc_workspace.clvr` | the layouts of the two workspaces |
| `zstd/zstd.clvr` | the C-ABI exports (the only file passed to `clever c` and `clever header`) |

## Workspaces instead of allocation

Both directions run inside one caller-provided byte buffer, the workspace. It plays the role
of libzstd's `ZSTD_DCtx` and `ZSTD_CCtx`.

**Decoder workspace** (`clever_zstd_dctx_size()`, 178,176 bytes):
- the Huffman tables: one-symbol (4096 U16 entries, `HUF_TABLELOG_MAX` = 12) and
  two-symbol (4096 U32 entries);
- the three sequence tables;
- the scratch for building tables;
- per-frame state: repeat offsets, table logs, whether tables may repeat, the sequence reader between batches;
- a batch of decoded sequences (4 are used; the area holds 128);
- the block's literals (128 KiB), plus 64 bytes of slack for 16-byte copies.

**Encoder workspace** (`clever_zstd_cctx_size(level, n)`):
- a fixed part: one block's literals, sequences, codes and output, and the entropy tables;
- the match finder's hash and chain tables, sized from the level and the input.

With a workspace, decoding and compressing allocate nothing. `clever_zstd_decompress_ws` and
`clever_zstd_compress_ws` are `@noabort(strict)`: no trap site, no allocation, no stack check
and no host call. The allocating entries `clever_zstd_decompress` and `clever_zstd_compress`
allocate a workspace whose size comes from constants, and for compression from the level and
the input length. It is never derived from the frame being decoded. They are plain
`@noabort`, which excludes the allocation's `out of memory` trap.

## Decoding

- **Frames:** follow libzstd's `ZSTD_decompressMultiFrame` / `ZSTD_decompressFrame`, the
  same checks in the same order with the same error codes. That covers header sizes, the
  reserved bit, window logs above 31, dictionary IDs (no dictionary is ever loaded),
  content-size mismatches and checksums.
  - The checksum is computed block by block: each block's whole 32-byte stripes go into
    XXH64's lanes right after it is decoded, while the bytes are still in cache.
- **Literals:** decoded into the workspace. Raw literals are copied there.
  - Huffman tables are always built at log 12, each entry repeated for the bits a shorter
    tree leaves unused. libzstd's fast decoder does the same at log 11.
  - The fast loops keep the bit window pre-shifted, so a symbol costs a shift, a table
    load and a shift (`w >> 52`, `w << len`).
  - Their loop conditions also keep 8 bytes of stream ahead of each pointer, and the window
    holds at most 63 consumed bits, so a reload is `BIT_reloadDStream`'s common case alone,
    with no branch.
  - The four streams are decoded together, four lookups per refill from each, so their
    latencies overlap. Each stream is then finished alone (`hufTail`): four symbols per
    branch-free refill while 8 bytes are left behind its pointer, then four per refill
    that moves back at most to the stream's start, then, once the window holds all that
    is left, one symbol per lookup with no refill. The stream must be consumed exactly.
    Streams of very different lengths in bytes (mixed content) end the four-stream loop
    early, so up to a fifth of a section's literals can go through this tail.
  - Sections of at least 16 Ki literals that average under 7 bits each use a two-symbol
    table instead (libzstd's X2 idea). It is built from the one-symbol table and kept for
    later blocks that reuse the tree. Each lookup yields one or two symbols.
- **Sequences:** decoded 4 at a time into the workspace, then executed. Two small loops
  replace one large one, and the compiler's fact engine stays within its per-function
  budget (below). Batches this small let the processor run one batch's copies while it
  decodes the next, as libzstd's single loop does: 3 to 6 measured 4-5% faster than 128
  (source code 6-9%), 2 slower. The reader, states and repeat offsets go through the
  workspace between batches; keeping them in registers instead (a tuple in and out)
  measured slower.
- **Execution:** a sequence's literals and match are copied 16 or 8 bytes at a time when at
  least 32 bytes of output room remain after the match, and exactly otherwise.
  - The first 32 bytes of literals, and the first 16 of a match at an offset of 8 or more,
    are copied inline. Only longer runs go to the small copy loops (`wildLits`,
    `wildMatch16`, `wildMatch8`), which most sequences never reach.
  - Decoding and execution stay separate loops, 4 sequences at a time. A fused loop
    (which kept `execSeq`'s per-sequence checks) measured slower on source code. Why was
    not established.
  - The decoding loop's speed depends on how clang compiles the repeat-offset choice:
    after inlining it becomes `csel`s, and a copy of the same loop that clang compiled to
    a branch tree ran 25-30% slower (round 5 notes, BENCHMARKS.md).
  - Offsets below 8 copy their first 8 bytes one at a time. After that they copy 8 bytes at
    a time from a multiple of the period at least 8 back.
  - A copy may write past the match: later sequences overwrite it, and only bytes within
    `dst_len` are ever written.

### Total on untrusted input

`@noabort` is an obligation that `clever prove` and `clever c --require-noabort` check on
every build. After the optimizer has run, no trap site may remain: no bounds check, overflow
check or shift check (SPEC-v3 §4.3 of cleverlang). A site counts as removed when interval
analysis, the linear fact engine (with a checked certificate) or the translation validator
accounts for it. `tests/run.sh` pins the exact obligation lines (`tests/noabort.expect`) and
fails when `tools/sites.py` finds any site left.

Getting there took explicit guards in the code, in the patterns below. Each guard either
returns a clean error or is a check that clang folds or hoists.

- **Local fact refreshes.** The fact engine follows at most 8 paths per function, and facts
  are lost when paths join. Each hot loop therefore starts with loop-invariant checks such as
  `ws.len >= WS_SIZE` and `cons <= 64`, which clang hoists or folds.
- **Self-guarded reads.** Table reads go through helpers that check their offset
  (`wsLoad64`, `cwGet*`), so the fact is next to the access.
- **Results of calls are opaque.** A caller checks a returned size against what is left
  before adding it.
- **Single exits.** An inline helper that returns a tuple has a single exit. An early tuple
  `return` followed by a loop made the engine skip the whole function.
- **Masks on derived values.** A value derived from a loaded or wrapping value gets a mask
  that is a no-op, for example `bitLook(..) & 0x7FFFFFFF`, rather than a wrapping add. The
  laws prove the masks change nothing (`bit_top_bounded`).
- **Overconsumed bitstreams are errors.** A reader that reads past the start of its stream
  is an error as soon as that happens. This bounds the consumed-bit counter.

Out-of-bounds reads of the source past its end cannot happen either. Every read is guarded,
and the reader zero-fills nothing. A stream shorter than 8 bytes is read byte by byte.

## Encoding

- **Frames:** one frame holds the whole input and always records its content size. It is
  single-segment when the input fits the level's window, else it has a window descriptor.
  An optional content checksum follows.
- **Blocks:** up to 128 KiB each. A block that is one byte repeated becomes an RLE block. A
  compressed block is kept only when it is smaller than its content, else the block is raw.
  The repeat offsets move only with a compressed block, because the decoder sees no
  sequences in the other kinds.
- **Literals:** raw, RLE, or Huffman.
  - Code lengths come from a two-queue Huffman tree. Lengths over 11 are clamped, then the
    Kraft sum is brought back to exactly 1, since the decoder infers the last weight.
  - Codes are canonical in the decoder's table order.
  - Weights are FSE-compressed when that fits in 127 bytes. One distinct weight value has no
    FSE form; the direct form holds at most 128 weights.
  - One stream is used below 256 literals and four from there. Huffman is kept only when it
    is smaller than raw.
- **Sequences:**
  - Each table is RLE when one code is present. Otherwise the predefined table or a new FSE
    table is used, whichever has the lower estimated cost including its description. Offset
    codes above 28 have no predefined form.
  - The bitstream is written from the last sequence back, flushing after the states, after
  the two lengths and after the offset (at most 63 bits pending).
- **Match finders:**
  - Levels 1–2 use a greedy parser over one hash table. Two positions are hashed and looked
    up per step (libzstd's pipelining). The most recent offset is tried first, one byte
    ahead, and positions are skipped faster the longer no match is found.
  - After each match, while the second repeat offset matches 4 bytes or more right at
    the new position, that match is recorded with no literals and no table lookup
    (libzstd's "immediate repcode", levels 1-4).
  - A candidate is taken from 4 equal bytes, as libzstd's: the minimum match (5 or 6
    bytes) only sets what is hashed.
  - Every candidate is compared 8 bytes at once against the word already loaded. A length
    below 8 comes from `ctz`, and `matchLen` is called only past 8 equal bytes.
  - At the usual table logs (level 1: 2^14 and 6 bytes; level 3: 2^17, 2^16 and 5 bytes),
    `writeBlock` takes instances of the two parsers with the logs as constants.
    `tools/gen_parsers.py` generates them into `parsers_fixed.clvr`, and the gate checks
    that file is current. A constant-argument call to an `inline fun` does not specialize:
    Clever keeps one out-of-line body.
  - Levels 3–4 use two hash tables (libzstd's double-fast): an 8-byte hash finds long
    matches and a 5-byte hash short ones, and a short match gives way to a long one at
    the next position.
  - Levels 5–12 use rows of 16 (libzstd's row-based match finder): a hash picks a row
    and a tag byte, and one compare of the row's 16 tags (two words, a zero-byte test)
    gives the candidates. Only those positions are compared, newest first, at most 16.
    The tags are not compared as a `Vec<U8, 16>`: with that compare in the module, the
    direct wasm route decoded 1.3× slower. The row tables' indices come from hashed
    input, which the fact engine does not bound, so each access checks itself
    (`cwGet`/`cwPut`).
  - Levels 13–19 use hash chains, deeper than a row. Both use libzstd's gain heuristic
    for lazy steps.
  - Tables are sized from the input. There is no binary-tree or optimal parser, so levels
    16–19 compress worse than libzstd's (see BENCHMARKS.md).

## What is proven, what is tested

Proven by the Clever kernel (`clever prove`, standard axioms only, no `sorry`), 17 laws:

| Law | File | Engine | Says |
|---|---|---|---|
| `zerr_is_error`, `error_code_roundtrip` | errors.clvr | bv | every error code is an error, and its code reads back |
| `highbit_spec` | bitstream.clvr | bv | `highbit32` is floor(log2) |
| `bit_top_field` | bitstream.clvr | bv | a field of n bits on top of the window reads back as itself (both read forms) |
| `bit_top_bounded` | bitstream.clvr | bv | a read of n bits is below 2^n (the decoder's no-op masks) |
| `bit_top_zero` | bitstream.clvr | bv | a read of no bits is 0 |
| `bit_top_fast` | bitstream.clvr | bv | the one-shift read equals the two-shift one for 1 <= n <= 63 |
| `bit_write_read` | bitwriter.clvr | bv | what the encoder's writer appends, the decoder's first read returns |
| `fse_state_in_range` | fse.clvr | bv | an FSE state step stays in the table, and the table builder's wrapping subtraction never wraps |
| `xxh_mix33_inv`, `xxh_mix29_inv`, `xxh_mix32_inv`, `xxh_p2_inv`, `xxh_p3_inv`, `xxh_avalanche_bijective` | xxhash64.clvr | bv, ring, rewriting | XXH64's finalizer is a bijection (each step has a proven inverse) |
| `ll_tables_closed_form`, `ml_tables_closed_form` | block_enc.clvr | decide | the decoder's code tables equal closed forms, every entry |

Tested, not proven (`tests/tested_laws.txt`; the gate property-tests them):

- `ll_code_covers` and `ml_code_covers`: every literal length below 2^17 and every match
  length from 3 to 2^17 + 2 lies in the range of the code the encoder picks. In other
  words, the encoder's codes are the decoder's.
  - `tests/check_codes.py` checks every value against an independent model.
  - The kernel's bit-blaster refuses the claim, because its term exceeds 100,000 nodes, and
    evaluating all 2^17 values exceeds the data kernel's budget.
  - Composed with the two table laws, this would prove that the encoder's codes are the
    decoder's.

**Law quality:**
- `clever laws --vacuity`: every law's precondition is satisfiable both ways.
- `clever spec-mutate --fn F` on the functions the laws specify kills every
  behaviour-changing mutant: `highbit32`, `bitTop`, `bitTopFast`, `fseNb`, `fseBase`, the
  XXH64 steps, `llBaseF`, `mlBaseF` and `zerr`.
- The exception is `bwAcc`, at 15 of 19: its law appends only to an empty accumulator.
- Whole-file mutation scores are lower (15–42%) because most functions have no law. Their
  behaviour is pinned by the differential tests instead.

**Not proven** (each is covered by tests):
- that the decoder implements RFC 8878, and the round trip `decompress(compress(x)) == x`;
- that the backends compile the Flow faithfully (C and the LLVM wasm route are tested);
- Clever's direct Wasm emitter is proven on its fragment (cleverlang `docs/perf/WASM-DIRECT.md`).

`@noabort` is a check of each build, not a theorem of the Lean model. It rests on:
- the range analysis, whose rules are proven;
- the linear engine's certificates, checked by a checker proven sound;
- the translation validator's walker, proven on scalar code and trusted beyond;
- Lower, which is tested.

SPEC-v3 §4.3 of cleverlang says exactly what "proven" means there.

## RFC rules checked exactly

On valid frames the decoder's output and verdicts are libzstd 1.5.7's: the gate checks
every corpus frame against it. On corrupted input the decoder also checks these RFC 8878
rules exactly:

- **§4.2.2:** a Huffman literal stream must be entirely and exactly consumed.
- **§3.1.1.3.2.1.2:** the sequence bitstream must be entirely consumed. Reading past its
  start is an error at once.
- **§3.1.1.2.4:** Block_Maximum_Size bounds the decompressed size of every block, raw,
  RLE and compressed.

Where the differential fuzzer's verdicts differ, `tests/triage.py` maps Clever's rejection
to the check that made it, using an instrumented build in which every corruption check has
its own code. The gate fails unless that check is one of the three rules above.

Not checked by the decoder: that offsets stay within Window_Size (§3.1.1.1.2). A one-shot
decoder holds the whole output, so an offset may reach back to the frame's first byte. The
encoder never emits an offset beyond the frame's window. `tests/window.py` checks every
large test frame with an instrumented decoder that rejects one; it fails on the encoder
as it was before this was fixed.

## What the compiler taught us

These are notes for cleverlang; each was worked around here.

- **Fact-engine budgets.** The engine gives up on a function past 2000 queries or 8 paths,
  and the report then says `kept: opaque`. Large inlined functions hit this. Splitting a
  function, or adding a local guard, fixes it.
- **Early tuple returns.** An early `return` of a tuple followed by a loop made the engine
  skip the whole function.
- **Wrapping taint.** The optimizer turns checked arithmetic it has proven into wrapping
  arithmetic before the linear engine runs, and the engine then treats those values as
  `wrap`-tainted. A mask after the operation, `(x << 3) & 511`, gives it a bound back.
- **`clz` is not bit-blasted.** A law over `clz` falls back to exhaustive evaluation, which
  blew past 27 GB on 32 bits. `highbit32` is a binary search instead.
- **Term size.** Laws over loops, and laws whose functions nest long `if` chains, exceed the
  bit-blaster's 100,000-node limit. `tools/prove.sh` caps each run at 6 GB.
