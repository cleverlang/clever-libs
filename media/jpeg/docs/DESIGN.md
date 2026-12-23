# Design

A JPEG (ISO/IEC 10918-1, JFIF) decoder for baseline, extended-sequential and progressive
Huffman streams, and a baseline encoder, written in Clever with no `unsafe`. This document
covers the reference the code is held to, the layout of the code, how it stays total on
untrusted input, the strict rules it enforces beyond libjpeg-turbo, what is proven and what
is only tested, and the performance techniques.

BENCHMARKS.md holds the numbers.

## The reference: libjpeg-turbo, bit for bit

JPEG does not define one right output: the IDCT, the chroma upsampling filter and the color
conversion are each allowed some error. A decoder that is only "close" can only be tested
with tolerances, and tolerances hide bugs. So the decoder computes, on every stream it
accepts, **exactly the bytes libjpeg-turbo 3.2.1 gives with its default settings on arm64**
(`JDCT_ISLOW`, fancy upsampling, NEON):

| Stage | Definition matched |
|---|---|
| Dequantization | 16-bit wrapping product (`vmul_s16`; `ISLOW_MULT_TYPE` is 16 bits) |
| IDCT | `jidctint-neon.c`: the Loeffler-Ligtenberg-Moschytz 13-bit fixed-point IDCT, pass 1 on columns descaled by 11 bits into 16-bit lanes, pass 2 on rows, the high half of the sum rounded by 2 more bits and saturated to a signed byte, plus 128 |
| Upsampling | `jdsample.c`: the triangle filters `h2v1_fancy` (3:1, bias 1 then 2), `h2v2_fancy` (9:3:3:1, bias 8 then 7), `h1v2_fancy` (3:1 vertically, bias 1 then 2), sample replication for every other integral ratio and for components at most 2 samples wide |
| Edges | the row above the first and below the last *real* sample row is that row; a row's width is the component's real width `ceil(w * h_i / h_max)` |
| Color | `jdcolor.c`: `R = Y + 1.40200 Cr`, `G = Y - 0.34414 Cb - 0.71414 Cr`, `B = Y + 1.77200 Cb` in 16.16 fixed point with its rounding, clamped to 0..255 |
| Color space | libjpeg's rule: JFIF marker → YCbCr; Adobe marker → its transform flag; else component ids `R`,`G`,`B` → RGB; else YCbCr |

Where libjpeg-turbo's C code and its NEON code differ (only on coefficients outside the
range an encoder can produce: the C code multiplies in 32 bits and clamps through a wrapping
table, the NEON code wraps to 16 bits and saturates), the NEON code is the reference, since
it is what runs on this machine. The scalar wasm build runs the same lane arithmetic, so
all three builds agree with each other on every input, valid or not.

The encoder is held to the same standard in the other direction: for the same pixels,
quality and subsampling, **its output is byte for byte the file libjpeg-turbo writes**
(`jpeg_set_defaults`, `jpeg_set_quality(q, TRUE)`, baseline, standard Huffman tables):
`jccolor.c`'s RGB→YCbCr tables, `jcsample.c`'s box downsampling with alternating bias, edge
replication, the `jfdctint.c` forward DCT, rounding division by the quantizer, dummy blocks
that repeat the previous DC, and the same marker sequence.

Rust's zune-jpeg and jpeg-decoder use other IDCTs and filters, so against them the tests
compare verdicts and bound the per-sample difference; they are speed baselines, not pixel
references.

## Modules

| File | What |
|---|---|
| `src/errors.clvr` | results and errors: a value, or `0 - code` |
| `src/tables.clvr` | zig-zag orders, standard quantization and Huffman tables, the quality scaling |
| `src/bits.clvr` | the entropy-coded segment's bit reader: 64-bit MSB-first buffer, 0xFF stuffing, markers |
| `src/huffdec.clvr` | Huffman decoding tables from a DHT segment: canonical codes, the 10-bit fused lookup, the pair tables, the long-code path |
| `src/markers.clvr` | the marker walk: SOI, APPn/COM, DQT, DHT, SOF0/1/2, DRI, SOS, RSTn, EOI; frame geometry |
| `src/scan.clvr` | sequential MCU decoding |
| `src/prog.clvr` | progressive scans: DC/AC first and refinement passes, EOB runs, the coefficient store |
| `src/idct.clvr` | the 8x8 IDCT in `Vec<U16, 8>` / `Vec<U32, 4>` lanes, with DC-only and sparse variants |
| `src/upsample.clvr` | the fancy and replicating upsamplers |
| `src/color.clvr` | YCbCr→RGB/RGBA/gray rows; RGB→YCbCr for the encoder |
| `src/decode.clvr` | the decoder: workspace layout, the strip pipeline, output |
| `src/fdct.clvr` | the forward DCT and quantization |
| `src/huffenc.clvr` | the encoder's bit writer and block coder |
| `src/encode.clvr` | the encoder: sampling, MCU assembly, markers |
| `src/api.clvr` | the C ABI exports (the only file passed to `clever c`, `clever header`, `clever wasm`) |

## Workspaces instead of allocation

Every export is `@noabort(strict)`: no trap site, no allocation, no stack check, no host
call. Buffers come from the caller, sized by functions of the input
(`clever_jpeg_decode_ws_size(src, fmt)`, `clever_jpeg_encode_ws_size(w, h, fmt, subsamp)`).
The workspace's previous contents never matter.

Decoding has two modes, chosen from the headers:

- **Strip mode**: one sequential scan that holds every component (nearly every baseline
  file). The workspace holds the tables, one coefficient block, and per component a strip
  of one MCU row of samples plus two rows of history. Memory does not grow with the image
  height, and every sample is written and read while it is in the L1/L2 cache.
- **Stored mode**: progressive files and sequential files with more than one scan. The
  workspace also holds every quantized coefficient (2 bytes each, MCU-padded). All scans
  are decoded into it, then the same strip pipeline runs over it.

## Decoding

1. `parseHeaders` walks the segments up to the first SOS: tables, the frame, the restart
   interval, the JFIF/Adobe flags. Every segment length is checked against the data.
2. Each scan's entropy-coded segment is decoded MCU row by MCU row.
3. After each MCU row (strip mode) or after the last scan (stored mode), blocks go through
   the IDCT into the component strips; the output rows that have all their context are
   upsampled, converted and written.

### Entropy decoding

- **Bit buffer.** 64 bits, the next bit at the top. The refill loads 8 bytes big-endian
  and tests them for 0xFF with one word operation; without one (the usual case) it ORs
  them in and advances by the whole bytes that fit, with no loop and no per-byte branch
  (libjpeg-turbo tests every byte). With one, a byte-wise path removes stuffing zeros and
  stops at a marker; past a marker the buffer is fed zeros that are counted, and a block
  that used any of them is an error.
- **Fused lookup.** A 10-bit table per code maps the next bits to (total bits of the
  symbol, run, value size, value). When the codeword and its value bits together fit in 10
  bits, the entry holds the finished, sign-extended coefficient. Otherwise the value comes
  from the buffer with a branch-free `EXTEND`. Either way the bit buffer's next state is
  one lookup and one shift by the entry's low 6 bits; the value's extraction is off that
  dependency chain, which is what bounds a Huffman decoder's speed. Codes longer than 10
  bits are resolved without a loop: the canonical limits do not decrease with the length,
  so the length is 11 plus the number of limits the 16-bit window has reached.
- **Pair tables.** That chain is still one lookup a symbol, so the AC tables of a sequential
  strip scan (and of progressive AC first scans of at least 1024 blocks) get a second table
  made from the first: one 10-bit lookup gives up to two coefficients, and an EOB after
  them. The entry holds the bits to skip, both positions and values, and a bound `m`: it
  applies at position `k` when `k + m <= 64`, which is exactly the block's own rule that
  nothing runs past coefficient 63 and nothing follows it (law `pair_applies`). Anything
  else takes the one-symbol path, which reports the errors. Both values are always stored,
  the second first, so an entry with one coefficient costs no branch.
- **Dequantization** is a vector multiply as the IDCT loads the block. The decoder knows the
  position of the last coefficient without looking at the block.
- **Progressive AC scans** have one component. A first scan skips all the blocks of an EOB
  run in a row at once. A refinement makes a 64-bit mask of the block's nonzero
  coefficients in zig-zag order (`lookup64`), finds the place of a new coefficient with bit
  operations, and applies the correction bits, which are close to random, without a branch
  (law `refine_branch_free`).
- **Restart intervals** reset the predictors and the bit buffer; the marker must be the
  expected RSTn at exactly the expected byte.

### IDCT

`idct.clvr` is the reference arithmetic above, 8 columns at a time. Three variants compute
the same function: full; **sparse**, when the last nonzero coefficient is among the first
ten in zig-zag order, which keeps it in the top-left 4x4 (law `sparse_prefix`; about half
the multiplies in each pass); and **DC-only**, a splat of one value. Dropping terms that
are zero is exact in wrapping integer arithmetic, so the variants agree by construction,
and the tests check it. libjpeg-turbo finds such cases by OR-ing rows of every block; here
the entropy decoder already knows. In stored mode the block is tested as it is loaded.

**Signed products.** Both transforms use signed widening products (`mulWideSLo`/`Hi`:
`SMULL`/`SMLAL`). They used to bias every input (`x' = x ^ 0x8000`, `c x = c x' - 32768 c`)
because the language had only unsigned ones; the laws of that form (`bias_*`,
`fdct_bias_*`) are kept, and show it is the same sums. In the sparse IDCT each odd output is
two products (laws `sparse_constants_*`).

**Output.** The samples leave pass 2 as columns; pairs of columns are packed into 16-bit
lanes and zipped twice into rows of 8 bytes (12 instructions instead of a second 16-bit
transpose and 8 narrowings).

### Upsampling and color

Rows are produced 16 pixels a step: the triangle filters in 16-bit lanes, the color
conversion in 16- and 32-bit lanes with the constants chosen so that every one of the 2^24
inputs gives `jdcolor.c`'s result (laws `ycc_r_exact`, `ycc_g_exact`, `ycc_b_exact`), and
RGB/RGBA written through `interleave3`/`interleave4` (`ST3`/`ST4`).

## Encoding

RGB, RGBA or gray input, quality 1..100, 4:4:4 / 4:2:2 / 4:2:0, optional restart interval;
baseline, Annex K tables, JFIF header. One MCU row at a time:

1. `fillMcuRow`: rows are converted 16 pixels a step (`LD3`/`LD4` + indexed-lane unsigned
   widening `UMULL`/`UMLAL` using `~x = 255 - x` so all RGB→YCbCr terms are positive, law
   `rgb_ycc_pos_exact`). For interior 4:2:0 and 4:2:2 rows (`rgbRows420`, `rgbRow422`),
   the chroma box-filter downsampling with libjpeg's alternating bias is fused in
   registers, eliminating intermediate full-resolution chroma strip writes and reads.
   Rows below the image follow libjpeg's two rules (the last row of a sampling group, then
   the last downsampled row).
2. `fdctQuant`: the forward DCT in 16-bit vector lanes with signed products
   (workspace-loaded constants for indexed-lane `SMULL`/`SMLAL` with zero vector spills),
   quantization by `mulHi` + `mulHiDblRound` (`SQRDMULH`, `PMULHRSW`) returning magnitude and sign mask,
   fused NEON zig-zag scatter (`lookup64`), DC-only fast exit, and 16-coefficient quarter
   packing (`pack16`, `lookup16`) producing packed `(nb << 12) | bits` entries directly in
   zig-zag order.
3. `encodeBlock`: walks the set bits of the AC mask (`ctz`) directly on zig-zag packed
   coefficients using a pre-shifted Huffman table `ENC_HUFF2` (law `enc_huff2_matches`)
   storing `(code << nb) | ((len + nb) << 26)`. Fast paths fuse `DC + EOB` and
   `DC + AC[0] + EOB`, and the general AC loop is 2x-unrolled with `putBits2` (accumulating
   two symbols into one 64-bit store) plus `last AC + EOB` fusion. Pending unstuffed bytes
   are staged in a workspace-resident 4 KB buffer carried across MCUs and MCU rows, and
   flushed in `>= 2560 B` bursts through a 64-bit SWAR `stuffCopy` (`storeLe64` when no
   `0xFF` byte is present, branchless `storeLe16` + `cinc` otherwise).
4. Interior 4:2:0 and 4:4:4 MCU rows run straight-line fast paths without dummy-block
   checks; edge blocks beyond a component's grid emit libjpeg's dummy blocks (DC equal to
   the previous block's, no AC).

## Total on untrusted input

`@noabort(strict)` is checked on every build by `clever prove` and
`clever c --require-noabort`: no bounds, overflow or shift check may survive the optimizer.
`tests/run.sh` pins the obligation lines (`tests/noabort.expect`) and fails if
`tools/sites.py` finds any trap site. The patterns are those of clever-png: self-guarded
table and workspace accesses, counted loops with `break`, wrapping arithmetic where a law
or a mask shows it is exact, and small functions the fact engine can see through.

## Strict rules

On valid input the output is libjpeg-turbo's. libjpeg-turbo also *recovers* from damaged
streams (it warns and decodes something); Clever rejects them. Every Clever-only rejection
is one of these, and the differential fuzzer checks that:

1. **Marker framing**: SOI first; only 0xFF fill bytes between segments (and restart
   markers, which some encoders write after the last interval and libjpeg-turbo skips); every segment
   length at least 2 and inside the data; exact lengths for DQT, DHT, SOF, DRI, SOS; EOI
   present. Bytes after EOI are ignored (cameras append thumbnails and MPF images there).
2. **Tables**: DQT precision 0 or 1, quantizers nonzero (libjpeg-turbo accepts 0); DHT
   classes and ids in range, at most 256 symbols, no code oversubscribed or all ones, DC
   categories at most 15; a scan may only name tables that were defined, except that tables
   0 and 1 default to the Annex K tables in a sequential frame, as in libjpeg-turbo
   (Motion-JPEG frames carry no DHT; its progressive decoder has no such default).
3. **Frame**: one SOF, before any SOS; 8-bit samples; nonzero dimensions at most 65500
   (libjpeg's limit); 1 or 3 components with distinct ids; sampling factors 1..4 whose
   ratios are integral.
4. **Scans**: components of the frame, each once, in frame order; sequential scans have
   `Ss = 0, Se = 63, Ah = Al = 0`; progressive scans follow G.1.1.1 (DC scans `Ss = Se = 0`,
   AC scans one component, `Ah` the previous `Al`, `Al <= 13`, first scans before
   refinements, DC before AC); at most 10 blocks per MCU; every component is covered by a
   sequential file's scans exactly once.
5. **Entropy-coded data**: no invalid code (in a sequential scan that includes the symbols
   0x10..0xE0, which libjpeg-turbo reads as EOB), no run past coefficient 63 or past a
   progressive band (libjpeg-turbo stores such a coefficient at position 63), no EOB run
   past the scan or a restart interval, no data consumed past a marker, no extra bytes
   before a marker (libjpeg-turbo drops up to 7 of them silently, and warns about more);
   restart markers exactly where and what they must be.
6. **Not supported** (a distinct error): arithmetic coding, lossless and hierarchical
   frames, 12-bit samples, CMYK/YCCK, DNL.

The fuzzer's tally shows which rules fire: of the gate's 30,000 mutated streams, 3,339
decoded identically in both (7 of them with a libjpeg-turbo warning), 17,894 were rejected
by both, 7,575 were rejected by Clever where libjpeg-turbo warned and recovered, and 1,191
where libjpeg-turbo decoded silently (by error code: zero quantizers 683, unsupported
frames 211, runs past the block 168, extra bytes 96, scan header fields 18, invalid
codewords 12, and one each of segment length, Huffman table and scan order). One stream
was skipped for its size. None was decoded by Clever and rejected by libjpeg-turbo, and no
pair of decodes differed.

## What is proven, what is tested

Proven by the Clever kernel (`clever prove`, no `sorry`, 68 laws; the table gives the main ones):

| Law | File | Says |
|---|---|---|
| `zigzag_bijection`, `zigzag_is_figure_a6`, `zigzag_padding` | tables | the scan order and its inverse are mutually inverse permutations of 0..63; the order is the walk of Figure A.6; the 16 entries after it are 63 |
| `enc_huff_is_canonical`, `enc_huff2_matches` | tables | the encoder's code table is the canonical code (Annex C) of the Annex K counts and symbols; the pre-shifted `ENC_HUFF2` table matches `(code << nb) \| ((len + nb) << 26)` |
| `extend_branch_free`, `extend_range` | bits | the branch-free `EXTEND` equals F.2.2.1's; its results are nonzero 16-bit coefficients |
| `refill_fast_count`, `has_ff_exact` | bits | a fast refill adds 4..8 whole bytes and leaves 57..64 bits; the one-word 0xFF test is exact |
| `fused_entry_sound` | huffdec | a fused entry's value is the value the unfused path extracts from the same bits |
| `entry_fused_fields`, `entry_plain_fields` | huffdec | entries pack and unpack without loss |
| `code_fits_table`, `limit_fits`, `canonical_prefix_free` | huffdec | a canonical code's entries lie inside the table; limits fit 16 bits; no longer code extends a shorter one (so the first length whose limit exceeds the window is the codeword's length) |
| `segment_advances`, `segment_data_span`, `be16_bytes` | markers | a checked segment lies inside the data and ends after it begins (the marker walk terminates); big-endian fields |
| `layout_sizes_fit` | decode | the workspace layout's sums stay below 2^40 for the largest frame |
| `perr_is_error`, `error_code_roundtrip`, `size_not_error` | errors | the error encoding |
| `bias_product`, `bias_even`, `bias_odd_0`, `bias_odd_3`, `bias_odd_12`, `bias_sparse` | idct | the unsigned-product form of every IDCT accumulator equals jidctint-neon.c's signed form; the sparse constants are the full ones with inputs 4..7 zero |
| `output_stage` | idct | the output stage equals NEON's rounding shift saturated to a signed byte, plus 128: a clamp to 0..255 |
| `sparse_constants_0..3` | idct | the sparse form's odd outputs are the full form's with inputs 5 and 7 zero |
| `pair_fields`, `pair_applies`, `pair_last` | huffdec | pair entries pack without loss; the test that lets one apply is the block's own rule; the loop's end gives the last coefficient's index |
| `refine_branch_free` | prog | the branch-free correction equals G.1.2.3's |
| `biased_clamp`, `ycc_g_complement` | color | the saturating add on biased luma is the clamp; the all-positive G sum is `jdcolor.c`'s modulo 2^32 |
| `sparse_prefix` | idct | the first ten zig-zag positions, and not the eleventh, are in the top-left 4x4 |
| `fdct_bias_even`, `fdct_bias_p1/p3/p5/p7`, `fdct_bias_z3`, `fdct_bias_z4`, `fdct_bias_constants` | fdct | the same for the forward DCT, in two-input pieces and the sums of their constants |
| `abs_by_mask` | fdct | the quantizer's sign handling |
| `ycc_r_exact`, `ycc_b_exact`, `ycc_g_exact`, `ycc_g_unsigned`, `ycc_offsets_bounded` | color | the vector formulas equal jdcolor.c's tables for every input; the offsets fit signed 16-bit lanes |
| `rgb_ycc_range`, `rgb_ycc_gray`, `rgb_ycc_pos_exact` | encode | RGB→YCbCr gives samples; gray gives Y = v, Cb = Cr = 128; the `~x` all-positive formula equals `jccolor.c` bit-for-bit |
| `quality_scale_range` | encode | the quality scaling cannot overflow |
| `value_bits_roundtrip` | huffenc | the bits the encoder appends for a value are the ones `EXTEND` maps back to it |
| `h2v1_is_sample`, `h2v2_is_sample`, `h2v2_edge_is_replication` | upsample | the triangle filters give samples; the edge rule is the general rule with the neighbor repeated |

**Not proven, tested instead:**
- that the decoder implements ISO/IEC 10918-1 and the encoder writes a conforming stream;
- that the vector code equals its lane-wise meaning (vector laws are outside the kernel's
  fragment): the laws above are about the scalar formulas the vectors implement;
- the reciprocal division of the quantizer (exhaustively checked by `tests/c/quantcheck.c` for
  every quantizer 1..255 and magnitude below 24,000);
- equality with libjpeg-turbo.

The tests are byte-for-byte agreement with libjpeg-turbo on the generated corpus (RGB, RGBA
and GRAY) and on 39,998 real files; 18,928 encodes compared with libjpeg-turbo's files; the
differential fuzzers under ASan/UBSan; both wasm routes against libjpeg-turbo.

## Tried and not kept, and what remains

- **Sign extension by shuffles** (duplicate the lanes, arithmetic shift): LLVM formed
  `SMULL` but kept a `TBL` and a `SHRN` per input. Replaced by the biased products.
- **A flushing bit writer** (32 bits out behind a test): the test mispredicted on about a
  third of the symbols; the branch-free writer made encoding 12–27% faster.
- **Building the Huffman lookup by runs of equal values** instead of entry by entry: 0.3%
  more instructions on the thumbnail. Not kept.
- **Not done**: the encoder on x86-64 runs at 0.71x of libjpeg-turbo's AVX2 code (Zen 5,
  BENCHMARKS.md). `fdctQuant` is 60 to 70% of it and works on one block in 128-bit lanes,
  with products as `PMULLW` + `PMULHW` + unpacks where libjpeg-turbo uses `PMADDWD` on 256-bit
  ones. Also the Wasm SIMD128 `lookup64` expansion cost in the encoder.

## What the compiler taught us

- **An index expression with a call snapshots the array.** `info[slot(c, f)]` made the
  compiler copy the 768-byte array before evaluating the (inline, pure) call, on every
  access: 3,700 instructions per output row, 60% of the decode time of a small image.
  Computing the index into a `val` first removes the copy.
- **Fact-engine idioms.** A masked sum indexes a byte place without a check, but an array
  needs the mask last (`(base + ((c & 3) << 3) + f) & 63`). A comparison on a variable
  elsewhere in the function can keep a masked access of it from being proven; an early
  `return` on the size and a mask at the access works. Values loaded from memory are
  opaque, and a product of two variables is never proven: sizes use wrapping arithmetic
  under a law that bounds them (`layout_sizes_fit`), and the final offset is guarded.
- **Vector loops** are proven when the loop condition restates the whole range
  (`i <= n && n - i >= 16 && o <= b.len && n <= b.len - o`); rounding `n` up with a mask
  hides the bound. So rows are processed in exact steps of 16 with a scalar tail, and no
  buffer needs slack for overruns.
- **LLVM and unsigned widening multiplies**: `acc +% mulWideLo(a, c)` becomes `UMLAL`, but
  `acc -% mulWideLo(a, c)` becomes a widen and an `MLA` by the negated constant rather than
  `UMLSL`.
- **Closed and small laws.** Table laws are `proof by decide` over a checking function; a
  bit-vector law with four 16-bit inputs under constant multiplies can exceed the solver's
  minute where the same statement split into two-input laws proves in a second.
