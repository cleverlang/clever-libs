# clever-brotli

Brotli (RFC 7932) in pure CleverLang: a complete, strict decoder and a fast encoder
(qualities 0..4), for WOFF2 fonts, `Content-Encoding: br` and `.br` files.

- **Decoder**: every part of the format: all three block categories with block switching,
  context modelling (all four context modes, literal and distance context maps with RLE and
  move-to-front), simple and complex prefix codes, `NPOSTFIX`/`NDIRECT`, the distance ring
  buffer, uncompressed and metadata meta-blocks, window sizes 10..24, and the 122,784-byte
  static dictionary with all 121 transforms (embedded as data, SHA-256 checked by the gate).
  Strict: whatever libbrotlidec rejects is rejected (padding bits, exuberant nibbles,
  reserved bits, over-long blocks, invalid distances, incomplete prefix codes), and so are
  trailing bytes after the last meta-block.
- **Encoder**: LZ77 over a 6-byte hash table (bucket sizes 1/1/1/4/8 for qualities 0..4),
  candidates ranked by the reference encoder's score (length against distance cost, the
  four last distances first), lazy matching from quality 2, skipping over incompressible
  data at 0 and 1; one prefix code per meta-block for literals, commands and distances (no
  block splitting, no context modelling), up to 256 KiB per meta-block, and a stored
  meta-block whenever compression would not pay. Its streams are decoded by libbrotlidec in
  the gate. On the benchmark files its streams at qualities 2..4 are smaller than
  libbrotlienc's at the same quality, and it is 1.35x to 4.4x faster than brotli-wasm with
  smaller streams (BENCHMARKS.md); over the gate's corpus of small files it is within 1%.
- **No allocation**: the caller provides the destination and a workspace. Every export is
  `@noabort(strict)`, proven: no input traps, overflows or reads out of bounds. 0 `unsafe`.
- **Fast**: in Node's V8, the wasm build decodes 1.1x to 2x faster than brotli-wasm and 3x to
  12x faster than the pure-JS `brotli` decoder (BENCHMARKS.md). Natively, libbrotlidec is
  still 5% to 20% faster than Clever's C.

## API

All functions are exported with the C ABI (a `Bytes` argument is a pointer and a length); see
`dist/clever_brotli.h`. Results are `uint64_t`: a size, or an error that
`clever_brotli_is_error` recognizes and `clever_brotli_error_code` turns into a code below.

```c
uint64_t clever_brotli_decode_ws_size(void);                 // 2,132,544 bytes
uint64_t clever_brotli_decode(uint8_t *dst, uint64_t dst_len,
                              const uint8_t *src, uint64_t src_len,
                              uint8_t *ws, uint64_t ws_len); // bytes written, or an error

uint64_t clever_brotli_encode_ws_size(uint32_t quality);     // 1.2 MB (q0) .. 3.2 MB (q4)
uint64_t clever_brotli_encode_bound(uint64_t n);             // n + 4 * (n / 256 KiB + 1) + 8
uint64_t clever_brotli_encode(uint8_t *dst, uint64_t dst_len,
                              const uint8_t *src, uint64_t src_len,
                              uint32_t quality,              // 0..4
                              uint32_t lgwin,                // 10..24 (the window: 2^lgwin - 16)
                              uint8_t *ws, uint64_t ws_len); // stream size, or an error

bool     clever_brotli_is_error(uint64_t r);
uint64_t clever_brotli_error_code(uint64_t r);
uint64_t clever_brotli_dictionary(uint8_t *dst, uint64_t dst_len); // the static dictionary
```

The decoder is one-shot: the whole stream in, the whole output out. Brotli streams do not
record their decoded size, so the caller gives the destination; a destination that is too
small gives `ERR_DST_TOO_SMALL` (WOFF2 and most containers record the size; otherwise grow
and retry). The workspace needs no initialization and may be reused. The encoder's output is
the same whatever the workspace held. With a destination of `clever_brotli_encode_bound(n)`
bytes encoding never fails for want of room.

| code | name | meaning |
|---:|---|---|
| 1 | DST_TOO_SMALL | the destination is too small |
| 2 | WS_TOO_SMALL | the workspace is smaller than the `_ws_size` function says |
| 3 | ARGUMENT | quality above 4, window outside 10..24, input of 4 GiB or more |
| 10 | WINDOW_BITS | invalid window size code (incl. large-window streams) |
| 11 | EXUBERANT_NIBBLE | MNIBBLES with a zero last nibble |
| 12 | RESERVED | a reserved bit set |
| 13 | EXUBERANT_META_NIBBLE | metadata length with a zero last byte |
| 14 | SIMPLE_HUFFMAN_ALPHABET | a simple prefix code's symbol outside the alphabet |
| 15 | SIMPLE_HUFFMAN_SAME | a simple prefix code lists a symbol twice |
| 16 | CL_SPACE | the code length code is incomplete or over-full |
| 17 | HUFFMAN_SPACE | a prefix code is incomplete or over-full |
| 18 | CONTEXT_MAP_REPEAT | a context map run passes its end |
| 19 | BLOCK_LENGTH | a command passes the meta-block's end |
| 20 | TRANSFORM | a dictionary reference to a transform above 120 |
| 21 | DICTIONARY | a dictionary reference to a word length without words |
| 22 | DISTANCE | a distance of 0 or less |
| 23 | PADDING | non-zero padding bits |
| 24 | TRUNCATED | the stream ends early |
| 25 | TRAILING | bytes after the last meta-block |
| 26 | INTERNAL | never seen; a defensive check |

## Files

- `src/`: the package (`brotli`): `api.clvr` exports; `decode.clvr` stream and meta-block
  loop; `header.clvr` window, meta-block headers, block types, context maps, preludes;
  `huff.clvr` prefix codes and their tables; `commands.clvr` the command loop (literals,
  copies, distances, dictionary words); `bits.clvr` the workspace layout and bit reader;
  `encode.clvr` + `huffenc.clvr` the encoder; `dict.clvr` the dictionary (generated by
  `tools/gendict.py`); `tables.clvr` transforms, context lookup, length codes (generated by
  `tools/gentables.py` from libbrotlicommon's tables); `errors.clvr`.
- `dist/`: `clever_brotli.c` + `.h` (one C file, no dependencies), `clever_brotli.wasm`
  (`clever wasm --direct`, Clever's verified emitter) and `clever_brotli.llvm.wasm` (the LLVM
  route, clang -O3 -msimd128; the faster one in browsers). Regenerate with `tools/dist.sh`.
- `docs/DESIGN.md`: how the decoder is built and what makes it fast;
  `docs/COMPILER_ISSUES.md`: compiler problems found and their workarounds.

## Tests

`tests/run.sh` (add `--full` for every window 10..24 and 300,000 fuzzing runs) is the gate:
proofs of every module and of every export's `@noabort(strict)`, no trap site left on C and
wasm, the dictionary's SHA-256, libbrotlienc's streams of a 49-file corpus at every quality
0..11, several windows and modes decoded exactly (and rejected one byte short and when
truncated), the encoder's streams at qualities 0..4 and windows 10/16/22/24 decoded by
libbrotlidec and Clever (also under ASan/UBSan), encoder fuzzing under ASan/UBSan (20,000
random inputs, 200,000 with `--full`: small skewed alphabets that produce every simple
prefix-code shape, runs and repeats, mutated slices of text; every quality, random windows
10..24, each stream decoded by libbrotlidec and Clever), differential fuzzing against libbrotlidec
for accept/reject and output agreement under ASan/UBSan, both wasm builds against Node's
zlib, and dist/ regenerating byte for byte. Needs Homebrew `brotli`, clang, node, python3.

## Proofs

Each export's `@noabort(strict)` is proven by `clever prove` (tests/noabort.expect). Laws
proven by bit-vector reasoning: the error encoding (`errors.clvr`: errors are recognized,
codes round-trip, sizes are never errors) and the encoder's arithmetic (`encode.clvr`:
`log2Floor` brackets its argument, every distance the encoder writes decodes back to itself
through the decoder's formula with its extra bits fitting their count, the bound covers the
input). The format logic itself is checked differentially against libbrotli, not proven.
