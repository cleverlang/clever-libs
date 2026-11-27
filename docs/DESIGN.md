# Design

A PNG (ISO/IEC 15948) decoder and encoder and a DEFLATE/zlib (RFC 1951/1950) inflater and
deflater, written in Clever with no `unsafe`. This document covers the layout of the code,
how it stays total on untrusted input, the strict rules it enforces beyond libpng, what is
proven and what is only tested, and the performance techniques.

## Modules

| File | What |
|---|---|
| `src/errors.clvr` | results and errors: a value, or `0 - code` (`isError(r)` is `r > 2^64 - 64`) |
| `src/checksum.clvr` | CRC-32 (slice-by-8, four interleaved registers joined in GF(2)), Adler-32 (64 bytes a step: four independent `udotU8` streams) |
| `src/huffdec.clvr` | Huffman decoding tables (primary 11/9/7 bits + subtables, libdeflate's table doubling), up to three literals per entry |
| `src/inflate.clvr` | the inflater: fast loop, checked slow loop, stored/fixed/dynamic blocks, the zlib wrapper |
| `src/huffenc.clvr` | length-limited code lengths (radix sort, Moffat-Katajainen, miniz's repair), canonical codes |
| `src/match.clvr` | the encoder's workspace, hash chains, longest match |
| `src/deflate.clvr` | the encoder: zlib's greedy and lazy parsers and level table, block writer, zlib wrapper |
| `src/chunks.clvr` | the chunk walk, IHDR/PLTE/tRNS rules, the image geometry (row sizes, Adam7 passes) |
| `src/filter.clvr` | scanline reconstruction (decoder) and filtering with libpng's heuristic (encoder) |
| `src/expand.clvr` | RGBA8 conversion and the Adam7 scatter |
| `src/decode.clvr` | PNG decoding: the workspace layout and the pipeline |
| `src/encode.clvr` | PNG encoding |
| `src/api.clvr` | the C ABI exports (the only file passed to `clever c`, `clever header`, `clever wasm`) |

## Workspaces instead of allocation

Every export is `@noabort(strict)`: no trap site, no allocation, no stack check, no host
call. Buffers come from the caller, sized by functions of the input:

- **Decoding** (`clever_png_decode_ws_size(src, fmt)`): the inflater's tables and state
  (22,048 bytes), the RGBA palette, an expanded pass row (RGBA8 with Adam7 only), the IDAT
  data made contiguous (only when there is more than one IDAT chunk), and the inflated image
  data plus 640 bytes of slack, so the inflater's fast loop runs to the end of the image.
- **Encoding** (`clever_png_encode_ws_size`): the deflate workspace (335,584 bytes: chain
  heads and links, a block's symbols, frequencies, lengths, codes, scratch) and the
  filtered rows.
- **Inflate / deflate**: fixed sizes (`clever_inflate_ws_size`, `clever_deflate_ws_size`).

The workspace's previous contents never matter (the deflate test compresses each input
twice over different garbage and compares).

## Decoding

1. `parsePng` walks the chunks, checking every CRC, and fills an info array.
2. The zlib stream is inflated into the workspace, straight from the source when there is
   one IDAT chunk. It must inflate to exactly the image's filtered size and end exactly at
   the end of the last IDAT chunk.
3. For non-interlaced `FMT_RAW` without bit padding (since Round 5), each row is reconstructed
   directly from the inflated workspace into `dst` (eliminating the workspace write and per-row
   copy), fusing the 8-bit indexed palette check into the copy (`copyCheckIdx8`) and running
   8-row dual-vector Average and Paeth wavefronts (`wave8x4AvgTo`, `wave8x4PaethTo`) across
   3- and 4-byte pixels. Other layouts (RGBA8, sub-byte padded rows, Adam7) reconstruct in
   place in the workspace, then copy, expand to RGBA8, or scatter to their Adam7 positions.

FMT_RAW is libpng's default output (deinterlaced, packed samples, 16-bit big-endian,
palette indices); the bits after a row's last pixel are 0. FMT_RGBA8 is libpng's
`png_set_expand` + `png_set_strip_16` + `png_set_gray_to_rgb` + `png_set_add_alpha(0xff)`:
tRNS colors are matched against the full stored samples before scaling.

### Inflate

- **Tables.** Litlen entries index 11 bits, distance entries 9, with subtables for longer
  codes. An entry holds the bits to consume (codeword plus extra bits), so a length or
  distance costs one lookup, one shift and one masked extraction. Single literal entries carry
  their byte in bits 8..15 and count 1 in bits 6..7. A top-down pass over the primary table
  (`addTriples`, since Round 5) packs up to three literals into any entry whose codes fit in
  11 bits (bytes in bits 8..31, count 1..3 in bits 6..7; law `multi_literal_entry`). The fast
  loop writes 4 bytes (within its slack) and advances by 1, 2 or 3. The pass is skipped when
  no two literal codes can fit.
- **Fast loop** (libdeflate's design, refined in Round 5): a branchless refill ORs in 8 bytes
  and advances by the whole bytes that fit, leaving 56..63 bits. The primary litlen entry `e`
  is preloaded before the refill so its table load overlaps the refill; one refill covers up
  to four literal entries (up to 12 literals), and when a primary match immediately follows a
  literal entry, the remaining ≥ 45 bits cover any primary length plus any distance without
  an intermediate refill. Shift counts are masked to 63, which is the hardware's own mask, so
  a shift by an entry's low bits is one instruction.
- **Match copies**: distance ≥ 16 copies its first 32 bytes without a length test as two
  paired 8-byte loads/stores (`ldp`/`stp` on arm64; scalar 64-bit on direct wasm), then 16
  bytes at a time; distance 1 (RLE) multiplies the byte by `0x0101010101010101` for a 32-byte
  head plus 16-byte splat loop; distances 2..15 are outlined (`copyMatchSlow`) with fast
  heads for distances 2, 4 and 8..15 so the hot loop stays spill-free. Copies may overrun by
  up to 31 bytes into room the fast loop keeps.
- **Slow loop**: one symbol at a time with every check. It refills a byte at a time and
  shifts in counted zero bytes past the input's end; consuming any of them means the
  stream is truncated.
- **Validity**: zlib's verdicts on codes. Oversubscribed codes are rejected. An incomplete
  code is accepted only as one code of length 1 (literal/length or distance), and its
  unused code decodes to an error. An empty distance code is valid; an empty code length
  code is not. Symbols 286, 287 and distance codes 30, 31 are errors. A distance before the
  first output byte is an error.

### Unfiltering

- **Up**: a 16-byte vector add.
- **Sub**: a prefix sum per vector, 16 bytes a step (15 for 3 bytes per pixel, 12 for 6),
  shift-and-add log2(pixels) times, plus the previous step's last pixel broadcast. Lanes
  past the step are blended back unchanged, because the store is in place.
- **Average**: 3 bytes per pixel runs as three scalar chains of two instructions each (an
  add with the byte zero-extended, then an add with the shift). 4 bytes per pixel keeps
  the pixel in a vector's low lanes, because the compiler's own vectorization of the scalar
  form moved lanes through general registers.
- **Paeth**: four (or three) channel chains in scalar code, with the branch-free predictor
  of law `paeth_spec`.
- **Runs of Average and Paeth rows (since Round 2):** `waveRows` reconstructs R consecutive
  rows together in one 16-byte vector, row r one pixel behind row r − 1 (a wavefront). Each
  row is a dependency chain, but different rows only meet through the row above: row r's b
  is row r − 1's result from the previous step, and its c is that step's b.
  - R is 16 rows for 1 byte per pixel, 4 rows for 2–4 bytes, and 2 rows for 6 and 8 bytes.
    A lane group (1, 4 or 8 bytes) is at least one pixel.
  - In a group wider than the pixel, the extra lanes are stored back as loaded.
  - The R − 1 pixels before and after the wavefront are done one at a time.
  - Average-only, Paeth-only and mixed groups are separate loops, so Average does not wait on
    the Paeth chain.
  - The predictors are the encoder's (law `paeth8_spec`) and `avg16` (law `avg_floor`).
  - Non-interlaced images only. Other rows, first rows and Adam7 passes go row by row as
    above.
  - Not for Average-only groups at 3 bytes per pixel: there each 4-byte group carries a
    wasted byte, and the single-row loop was 11% faster natively (10–22% in wasm) on
    photo-1920x1080-rgb.
  - Decoding GluedPaper went from 0.95× to 1.64× libpng and tap_sheet from 0.89× to 1.86×
    (BENCHMARKS.md, Round 2).

## Encoding

- **Filters**: as libpng chooses them by default. None for indexed images and bit depths
  below 8. Otherwise, per row, the filter whose filtered bytes, read as signed, have the
  smallest sum of magnitudes (ties go to the lower type). The encoder knows every pixel, so
  all five filters run 16 bytes a step. Paeth uses 8-bit lanes (law `paeth8_spec`):
  pa = |b − c| and pb = |a − c| are max − min, and pc is pa + pb saturating when the
  differences have the same sign, else |pa − pb|. Saturation is harmless because pa and pb
  are at most 255.
- **Compression**: zlib's level table and parsers. Levels 1–3 use the greedy parser, 4–9
  the lazy one, both with zlib's chain budget, good/nice cutoffs and TOO_FAR rule. Filtered
  images drop matches of five bytes or less, as libpng's Z_FILTERED strategy does.
  - A block ends every 16,383 symbols and is written in the smallest of stored, fixed or
    its own codes, compared exactly in bits.
  - Code lengths come from a radix sort and Moffat-Katajainen's in-place algorithm, limited
    to 15 bits (7 for the code length code) by miniz's repair. Every code gets at least two
    symbols, as zlib does, so every code is complete.
- **Output**: signature, IHDR, PLTE plus a tRNS trimmed after the last non-opaque entry,
  one IDAT (the zlib stream is written straight into it), IEND.

## Total on untrusted input

`@noabort(strict)` is checked on every build by `clever prove`,
`clever c --require-noabort`, and `clever wasm --require-noabort` (both LLVM and `--direct`).
No bounds, overflow or shift check may survive the optimizer. `tests/run.sh` pins the 17
obligation lines (`tests/noabort.expect`) and fails if `tools/sites.py` finds any C or wasm
trap site or if `tools/wasm_traps.py` finds any trap check reachable from a wasm export.
Getting there used these patterns:

- **Self-guarded accesses.** Table and workspace reads go through helpers that check the
  final offset, so the fact sits next to the access.
- **Bounded loops.** Loops that the fact engine cannot prove terminate (their measure
  depends on table entries) are `for` loops over a real bound with `break`, e.g. "each step
  writes at least one byte". A `while` whose condition loads memory keeps its measure check.
- **Wrapping where it is exact.** Bit counts and small sums use wrapping arithmetic with
  masks where the value provably fits: the inflater's bit count stays below 64, a block's
  bit cost below 2^40, and literal bytes are added as bytes. The laws and comments say why
  each one cannot wrap.
- **Overflow-safe sizes.** Image sizes go through `mulCapped`, which is exact or the limit
  plus one (law `mul_capped_exact`). Every size stays below 2^62, so no size is an error
  value (law `size_not_error`).
- **Small functions.** The fact engine follows at most 8 paths per function, so the block
  writer and the decoder are split into functions it can see through.

## Strict rules

On valid input the outputs are libpng's and zlib's, byte for byte. Clever also rejects
these, which libpng (and for 7–8 zlib) accept. Each is a rule of the PNG specification or
RFC 1950/1951; the differential fuzzer (`tests/c/dfuzz.c`) checks that every Clever-only
rejection is one of them.

1. **Every CRC**, critical and ancillary. libpng only warns on an ancillary chunk's CRC.
   Twelve Apple-shipped APNG stickers on this machine have bad CRCs on `fcTL` chunks and are
   rejected.
2. **Chunk order and validity**:
   - IHDR comes first (libpng lets unknown ancillary chunks precede it).
   - PLTE and tRNS appear at most once and before IDAT; tRNS comes after PLTE.
   - PLTE has 1..256 entries, at most 2^depth for indexed images, and never appears in a
     grayscale image.
   - tRNS has the right length for its type, never appears for types with alpha, and its
     samples fit the bit depth.
   - IDAT chunks are consecutive.
   - IEND is empty and last, with nothing after it.
   - Chunk types are four letters with an uppercase third letter (libpng 1.6.59 agrees).
   - Unknown critical chunks are rejected wherever they are (libpng skips them once the
     image data is read).
3. **Palette indices** must be inside PLTE. libpng only warns. The check runs only when PLTE
   has fewer than 2^depth entries. At depth 8 (`badIndex`) it takes the largest index of a
   row 64 bytes a step (`max` of 16-byte vectors, then `maxLane`); since Round 3 this
   halved the decode time of an indexed image whose rows are all filter None.
4. **The zlib stream must be valid to its end**: the Adler-32 matches, there are no bytes
   after it, and it inflates to exactly the image's size. libpng stops reading once it has
   the rows, so an error in the rest is only a warning to it.
5. **PNG streams keep every distance inside the window CINFO declares.** libpng's zlib
   enforces this only across its own read calls.
6. **`clever_zlib_decompress` / `clever_deflate_decompress` reject bytes after the stream.**
   zlib's `uncompress` ignores them.

## What is proven, what is tested

Proven by the Clever kernel (`clever prove`, no `sorry`, 21 laws):

| Law | File | Says |
|---|---|---|
| `crc_table_rows` | checksum | every slice-by-8 table entry is the bitwise CRC of its byte and k zero bytes |
| `adler_nmax`, `adler_chunk_lanes` | checksum | zlib's NMAX is the largest safe block; both 16-byte and 4-way 64-byte vector lanes cannot wrap |
| `perr_is_error`, `error_code_roundtrip`, `size_not_error` | errors | error encoding |
| `huff_rev_next` | huffdec | the bit-reversed increment is the reversal of the increment of the reversal (canonical code order) |
| `entry_packing`, `literal_entry`, `multi_literal_entry`, `sym_results_packable` | huffdec | table entries pack without carries; 1-, 2- and 3-literal entries hold their bytes, count and bit length without overlap |
| `deflate_tables_closed_form` | huffdec | the length/distance tables are RFC 1951 §3.2.5's closed forms and stay within 258 / 32768 |
| `mul_capped_exact` | chunks | the capped product is exact or the limit plus one |
| `row_bytes_fits` | chunks | row sizes are exact and below 2^34 for every bits-per-pixel a PNG has |
| `bits_per_pixel_cases` | chunks | every allowed (color type, depth) has one of those bits-per-pixel |
| `adam7_pass_cover`, `adam7_tables` | chunks | each Adam7 pass covers exactly its pixels |
| `paeth_spec`, `paeth_is_input` | filter | the branch-free Paeth equals ISO/IEC 15948 §9.4's, and is one of its inputs |
| `paeth8_spec` | filter | the 8-bit (vector-lane) Paeth equals it too |
| `avg_floor` | filter | the carry-free floor average of two bytes (the vector Average) is (a + b) / 2 |

Tested, not proven (`tests/tested_laws.txt`): `crc_seg_shift`, which says the CRC
combine constant is x^(2^14) mod P. It has no inputs, so the interpreter's run is a
complete check, but both kernels exhaust memory on its 14 unrolled GF(2) products.

**Not proven, tested instead:**
- that the decoder implements the PNG specification and RFC 1950/1951;
- the round trips;
- that the vector code equals its lane-wise meaning (vector laws are outside the kernel's
  fragment).

The tests are:
- byte-for-byte agreement with libpng on 1,688 generated PNGs (540 of them runs of
  Average/Paeth rows at widths around each wavefront's R) and 19,999 of 20,000 real ones (the
  other one has 97 KB after IEND: strict rule 2);
- 12,084 zlib streams;
- 2,240 compressed streams decoded by zlib;
- the encoder's round trips through libpng;
- 260,000 differential fuzz runs under ASan/UBSan;
- both wasm routes against libpng.

## Tried and not kept

- **A 12-bit literal/length table** (more two-literal entries on photographs): decoding
  was 4-7% slower on photographs and Adam7 images and equal elsewhere. Building and
  pairing 4,096 entries per block costs more than the extra pairs save.
- **The scalar Average for 4 bytes per pixel**: clang's SLP vectorizer turned it into lane
  moves on the dependency chain, 4% slower than the explicit vector form now used.

## What the compiler taught us

- **Fact-engine budgets.** A function with too many paths loses its facts at joins. Values
  loaded from memory (including a local array's elements) are opaque. A guard on the final
  offset, next to the access, works where a guard on its parts does not.
- **Loop measures.** A `while` measure is removed only if the condition is pure (no loads,
  no calls) and every path provably decreases it. Counted `for` loops with `break` avoid the
  question.
- **Signed integers are outside the bit-blaster's fragment.** The Paeth specification is
  written on U32 with every quantity offset by 256.
- **SLP vectorization can hurt.** clang turned the scalar 4-channel Average loop into lane
  moves on the dependency chain (slower). It does the same to the 4-channel Paeth: GluedPaper's
  Paeth rows took 54 ms, against 37–43 ms for the same C with `-fno-slp-vectorize` (Round 2). A
  dependency chain one row long cannot be fixed per row under default flags; the wavefront
  gives the vector R independent chains instead. Explicit `Vec` code avoided it; LLVM did not form
  a halving add from `(a & b) + ((a ^ b) >> 1)` after reassociating it.
- **A hardware intrinsic's reference body is code for every other target.** `udotU8` and
  `crc32u64` run their reference bodies in wasm, and a package cannot choose per target.
  Round 4 needed `udotU8`'s reference rewritten as vector arithmetic (cleverlang
  `caac42cb`): extracting its lanes had made LLVM-route wasm decode 47% slower. The CRC
  instructions' reference is bit-serial (11–23× slower in wasm), so CRC-32 stays slice-by-8.
- **Closed claims can still blow up** in both kernels when a value is used twice per
  unrolled step (the GF(2) product).
