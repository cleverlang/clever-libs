# Design

A JPEG (ISO/IEC 10918-1, JFIF) decoder for baseline, extended-sequential and progressive
Huffman streams, and a baseline encoder, written in Clever with no `unsafe`. This document
covers the reference the code is held to, the layout of the code, how it stays total on
untrusted input, the strict rules it enforces beyond libjpeg-turbo, what is proven and what
is only tested, and the performance techniques.

Sections marked **(plan)** describe work that is designed but not yet measured; they are
replaced by results as the work lands. BENCHMARKS.md holds the numbers.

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
| `src/errors.clv` | results and errors: a value, or `0 - code` |
| `src/tables.clv` | zig-zag orders, standard quantization and Huffman tables, the quality scaling |
| `src/bits.clv` | the entropy-coded segment's bit reader: 64-bit MSB-first buffer, 0xFF stuffing, markers |
| `src/huffdec.clv` | Huffman decoding tables from a DHT segment: canonical codes, the 10-bit fused lookup, the long-code path |
| `src/markers.clv` | the marker walk: SOI, APPn/COM, DQT, DHT, SOF0/1/2, DRI, SOS, RSTn, EOI; frame geometry |
| `src/scan.clv` | sequential MCU decoding with fused dequantization |
| `src/prog.clv` | progressive scans: DC/AC first and refinement passes, EOB runs, the coefficient store |
| `src/idct.clv` | the 8x8 IDCT in `Vec<U16, 8>` / `Vec<U32, 4>` lanes, with DC-only and sparse variants |
| `src/upsample.clv` | the fancy and replicating upsamplers |
| `src/color.clv` | YCbCr→RGB/RGBA/gray rows; RGB→YCbCr for the encoder |
| `src/decode.clv` | the decoder: workspace layout, the strip pipeline, output |
| `src/fdct.clv` | the forward DCT and quantization |
| `src/huffenc.clv` | the encoder's bit writer and block coder |
| `src/encode.clv` | the encoder: sampling, MCU assembly, markers |
| `src/api.clv` | the C ABI exports (the only file passed to `clever c`, `clever header`, `clever wasm`) |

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
- **Fused lookup.** A 10-bit table per AC code maps the next bits to (bits consumed, run,
  remaining size, value). When the codeword and its value bits together fit in 10 bits, the
  entry holds the finished, sign-extended coefficient, and the symbol costs one lookup and
  one shift. Otherwise the entry gives the code length and size, and the value comes from
  the buffer with a branch-free `EXTEND`. Codes longer than 10 bits (rare by construction of
  a Huffman code) go through the canonical `maxcode` walk.
- **Fused dequantization.** In strip mode each coefficient is multiplied by its quantizer
  as it is stored (in zig-zag order, so the table is read in step), and the decoder knows
  the position of the last nonzero coefficient without looking at the block.
- **Restart intervals** reset the predictors and the bit buffer; the marker must be the
  expected RSTn at exactly the expected byte.

### IDCT

`idct.clv` is the reference arithmetic above, 8 columns at a time. Three variants compute
the same function: full; **sparse**, when the last nonzero coefficient is among the first
ten in zig-zag order, which keeps it in the top-left 4x4 (half the multiplies in each pass);
and **DC-only**, a splat of one value. Dropping terms that are zero is exact in wrapping
integer arithmetic, so the variants agree by construction, and the tests check it.
libjpeg-turbo finds the same cases by OR-ing rows of every block; here the entropy decoder
already knows.

### Upsampling and color

Rows are produced 16 pixels a step: the triangle filters in 16-bit lanes, the color
conversion in 16- and 32-bit lanes with the constants chosen so that every one of the 2^24
inputs gives `jdcolor.c`'s result (laws `ycc_r_exact`, `ycc_g_exact`, `ycc_b_exact`), and
RGB/RGBA written through `interleave3`/`interleave4` (`ST3`/`ST4`).

## Encoding **(plan)**

RGB/RGBA/gray input, quality 1..100, 4:4:4 / 4:2:2 / 4:2:0 / gray, optional restart
interval. Color conversion, downsampling and the forward DCT in vectors; quantization by
exact rounding division; Huffman coding with the standard tables into a 64-bit bit writer
that stuffs 0xFF bytes eight at a time.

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

1. **Marker framing**: SOI first; only 0xFF fill bytes between segments; every segment
   length at least 2 and inside the data; exact lengths for DQT, DHT, SOF, DRI, SOS; EOI
   present. Bytes after EOI are ignored (cameras append thumbnails and MPF images there).
2. **Tables**: DQT precision 0 or 1, quantizers nonzero; DHT classes and ids in range, at
   most 256 symbols, no code oversubscribed or all ones, DC categories at most 15; a scan
   may only name tables that were defined.
3. **Frame**: one SOF, before any SOS; 8-bit samples; nonzero dimensions at most 65500
   (libjpeg's limit); 1 or 3 components with distinct ids; sampling factors 1..4 whose
   ratios are integral.
4. **Scans**: components of the frame, each once, in frame order; sequential scans have
   `Ss = 0, Se = 63, Ah = Al = 0`; progressive scans follow G.1.1.1 (DC scans `Ss = Se = 0`,
   AC scans one component, `Ah` the previous `Al`, `Al <= 13`, first scans before
   refinements, DC before AC); at most 10 blocks per MCU; every component is covered by a
   sequential file's scans exactly once.
5. **Entropy-coded data**: no invalid code, no run past coefficient 63, no EOB run past the
   scan, no data consumed past a marker, no extra bytes before a marker; restart markers
   exactly where and what they must be.
6. **Not supported** (a distinct error): arithmetic coding, lossless and hierarchical
   frames, 12-bit samples, CMYK/YCCK, DNL.

## What is proven, what is tested **(plan)**

Proven by the Clever kernel (`clever prove`, no `sorry`):

- **Zig-zag**: the scan order and its inverse are mutually inverse permutations of 0..63.
- **Huffman**: `EXTEND` (F.2.2.1) equals its branch-free form; a fused table entry's value
  is the value the slow path extracts from the same bits; entries pack and unpack without
  loss; canonical code assignment keeps codes below `2^len`.
- **IDCT**: the regrouped products of `jidctint-neon.c` equal `jidctint.c`'s formulation;
  the output stage's saturation equals a clamp to 0..255; the DC-only value is the full
  transform of a DC-only block.
- **Color**: the vector formulas equal `jdcolor.c`'s tables on all inputs; results are
  bytes.
- **Framing**: a checked segment lies inside the data and ends after it begins (the marker
  walk terminates); big-endian fields round-trip.

Tested, not proven: that the decoder implements ISO/IEC 10918-1; that vector code equals
its lane-wise meaning (vector laws are outside the kernel's fragment); equality with
libjpeg-turbo, which is what the corpus and the differential fuzzer check.

## Performance techniques **(plan)**

See BENCHMARKS.md for what each one bought and for the ones that were tried and not kept.
