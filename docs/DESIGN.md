# clever-utf8: design

A Unicode and Base64 library written in Clever: UTF-8 validation, UTF-8 ↔ UTF-16LE,
UTF-8 ↔ UTF-32, Latin-1 ↔ UTF-8 and RFC 4648 Base64 (standard and URL-safe). Every export
is `@noabort(strict)`, the sources hold no `unsafe`, the optimized C and both Wasm builds
keep no trap site, and nothing allocates: every output goes into a buffer the caller
passes.

## 1. Interface

All functions take borrowed slices; the C ABI (SPEC-v1 §3.5) passes each as `(ptr, len)`,
`len` in elements. UTF-16 is `uint16_t` code units in host order (little-endian on every
target Clever emits: the C `#error`s on big-endian), UTF-32 `uint32_t` code points.

| Export | Does |
|---|---|
| `clever_utf8_validate(src)` | UTF-8 validation |
| `clever_utf16le_validate(src16)` / `clever_utf32_validate(src32)` | UTF-16LE / UTF-32 validation |
| `clever_utf8_to_utf16le(dst16, src)` | validating transcode; result: code units written |
| `clever_utf8_to_utf32(dst32, src)` | validating transcode; result: code points written |
| `clever_utf16le_to_utf8(dst, src16)` | validating transcode; result: bytes written |
| `clever_utf32_to_utf8(dst, src32)` | validating transcode; result: bytes written |
| `clever_latin1_to_utf8(dst, src)` | always valid; result: bytes written |
| `clever_utf8_to_latin1(dst, src)` | validating; a character above U+00FF is `TOO_LARGE` (in simdutf's order: a 3- or 4-byte lead E0..F7 at once, C4..DF once its continuation byte is there) |
| `clever_utf16_len_from_utf8(src)`, `clever_utf8_len_from_utf16le(src16)`, `clever_utf8_len_from_utf32(src32)`, `clever_utf8_len_from_latin1(src)` | the exact output size of the transcode of a **valid** input (on invalid input, a number no larger than the input's worst case) |
| `clever_base64_encode(dst, src, opt)` | characters written |
| `clever_base64_decode(dst, src, opt)` | bytes written; strict (§4) |
| `clever_base64_encoded_len(n, opt)`, `clever_base64_decoded_len(src, opt)` | sizes: the encoding of `n` bytes; the bytes a successful decode of `src` writes (from its length and final `=` alone) |
| `clever_utf8_is_error(r)`, `clever_utf8_error_code(r)`, `clever_utf8_error_pos(r)` | read a result |

### Results

Every result is a `U64`. Below 2^63 it is a count (of validated input units for the
validators, of output units for the transcoders). An error is
`2^63 | code << 48 | pos`: `pos` (below 2^48) is the input position, in input units, at
which the error is detected, and `code` is simdutf's `error_code` numbering, so a result
can be compared with simdutf's `result{error, count}` field by field:

| code | name | meaning here |
|---|---|---|
| 1 | `HEADER_BITS` | a UTF-8 byte F8..FF |
| 2 | `TOO_SHORT` | a UTF-8 lead byte not followed by enough continuation bytes (also truncation) |
| 3 | `TOO_LONG` | a UTF-8 continuation byte where a character starts |
| 4 | `OVERLONG` | C0/C1 leads, E0 80..9F, F0 80..8F |
| 5 | `TOO_LARGE` | above U+10FFFF (F4 90.., F5..F7; UTF-32 > 0x10FFFF); above U+00FF for Latin-1 output |
| 6 | `SURROGATE` | U+D800..DFFF in UTF-8 or UTF-32; an unpaired surrogate in UTF-16 |
| 7 | `INVALID_BASE64_CHARACTER` | a byte outside the alphabet, or a misplaced `=` (after a full group, more than two, more than the group needs, or followed by another byte); `pos` the byte, or the first `=` |
| 8 | `BASE64_INPUT_REMAINDER` | a final group of one character, or padding that is not exactly right |
| 9 | `BASE64_EXTRA_BITS` | the unused bits of the last group are not zero |
| 10 | `OUTPUT_BUFFER_TOO_SMALL` | `dst` is too short. Transcoders: `pos` is the input position of the first character that did not fit. Base64: checked first, against the size of a successful result (`clever_base64_encoded_len`, `clever_base64_decoded_len`), `pos` 0 |

The UTF-8 error and its position are those of simdutf's scalar `validate_with_errors`
(which its SIMD kernels reproduce): scanning characters from the start, at the first one
that is not well formed, in this order: a continuation byte as a lead (`TOO_LONG`), F8..FF
(`HEADER_BITS`), too few continuation bytes, including the end of input (`TOO_SHORT`),
then the value checks (`OVERLONG`, `SURROGATE`, `TOO_LARGE`); `pos` is the lead byte.
After an error a transcoder's `dst` holds unspecified bytes; nothing outside `dst` is
written, ever.

## 2. Encodings (RFC 3629, RFC 2781, RFC 4648)

**UTF-8** (RFC 3629 §4): the well-formed sequences are exactly

    00..7F | C2..DF 80..BF | E0 A0..BF 80..BF | E1..EC 80..BF 80..BF | ED 80..9F 80..BF
    | EE..EF 80..BF 80..BF | F0 90..BF 80..BF 80..BF | F1..F3 80..BF 80..BF 80..BF
    | F4 80..8F 80..BF 80..BF

**UTF-16** (RFC 2781): a scalar below U+10000 is one unit; above, `0xD800 + ((c - 0x10000)
>> 10)` then `0xDC00 + (c & 0x3FF)`. A high surrogate not followed by a low one, or a low
one not after a high one, is `SURROGATE` at its index.

**Latin-1**: byte `b` is U+00`b`.

## 3. Algorithms

All vector code uses `Vec<U8, 16>` (and its `U16`/`U32` reinterpretations) and only
primitives that the direct Wasm backend keeps as `simd128` (`lookup16`, `shuffle`,
`shuffle2`, shifts, and/or/xor, add/sub, `eq`/`lt`, saturating add/sub, `anyNonZero` /
`allNonZero`, reinterpretation), so one source gives NEON in C, SIMD128 by the LLVM Wasm
route and SIMD128 by `clever wasm --direct`. Bit masks of lanes are packed by an and with
lane weights and a multiply per 64-bit half (`mask16`).

- **UTF-8 validation**: Keiser & Lemire, *Validating UTF-8 in less than one instruction
  per byte* (2021): per 16 bytes three `lookup16` of nibbles of the previous and current
  byte give the 2-byte errors; a saturating compare of the bytes two and three back marks
  where a continuation must be. 64 bytes a step, with a 64-byte all-ASCII test first. On
  an error the scalar validator runs again from three bytes before the block that flagged
  it (a character starts at most three bytes before) to find the position: the vector
  code only says *whether*.
- **UTF-8 → UTF-16 / UTF-32 / Latin-1** (`src/compact.clv`): 16 bytes a step, starting
  at a character boundary. All ASCII: zero-extend by shuffles with a zero vector, 64 bytes
  a step while the next 48 are ASCII too. Five 3-byte characters at lanes 0, 3, 6, 9, 12
  (CJK): three fixed shuffles gather their bytes and three shifts their code points;
  overlong and surrogate values send the window to the general code. Otherwise a
  *window*: every lane is classified (ASCII, continuation, 2-, 3-, 4-byte lead); the
  window is taken in vectors when every continuation byte is exactly where a lead wants
  one, no lead is C0, C1 or F5..FF, and E0, ED, F0, F4 are followed by their RFC 3629
  second-byte ranges (Keiser–Lemire's rules written per lane). The characters that end in
  the window (16, 15, 14 or 13 bytes of it) are decoded in 16-bit lanes from each byte and
  the two or three after it; for UTF-16 a 4-byte character puts its high surrogate in its
  lead's lane and its low surrogate in the next lane. The lanes that hold a unit are
  packed to the front by `lookup16` with a row of a 256-entry table indexed by 8 bits of
  the lane mask (`src/tables.clv`, made by `tools/gen_tables.py`), per half; each half is
  a 16-byte store at the running offset. Lane masks are packed to bits by an and with the
  lane weights and one multiply per 64-bit half. A window that fails goes through the
  scalar decoder one character, which reports the error if there is one. UTF-32 takes
  1–3-byte windows (a 4-byte character goes the scalar way); Latin-1 takes windows of ASCII
  and C2/C3 pairs.
- **UTF-16 → UTF-8** (and UTF-32 → UTF-8 after narrowing 16 code points below 0x10000 to
  16-bit units): 16 units a step. ASCII: narrow by a shuffle (32 a step when the next 16
  are ASCII). No surrogate: per 8 units, all 2-byte (one 16-byte store of lead /
  continuation pairs), all 3-byte (two shuffles interleave the (lead, second) pairs and
  the third bytes: 24 bytes), 1–2 bytes (2-byte slots compacted), else 4-byte slots
  compacted. With a surrogate: one character the scalar way.
- **Latin-1 → UTF-8**: 16 bytes a step; ASCII copied (64 a step), else 2-byte slots
  compacted.
- **UTF-8 → Latin-1**: see above (windows of ASCII and C2/C3 pairs).
- **Base64 encode**: 48 input bytes → 64 characters a step (four 16-byte loads), then 12
  → 16: a shuffle spreads each 3-byte
  group across a 32-bit lane, shifts and masks give the four 6-bit values, and Muła's
  `lookup16` of an offset (indexed by a saturating subtraction and a compare) adds the
  ASCII offset of the value's range. URL-safe differs only in two table entries.
- **Base64 decode**: 64 characters → 48 bytes a step while all are in the alphabet, then
  16 → 12: Muła's nibble classification (two
  `lookup16` of the high and low nibble, and-ed, zero iff the character is in the
  alphabet), a `lookup16` of the high nibble gives the offset to the 6-bit value, then
  shifts and a shuffle pack 4 × 6 bits into 3 bytes. The last group (with `=`) and short
  inputs go through the scalar decoder.

The scalar code is the reference: every vector path is a fast path for inputs on which it
computes what the scalar code computes, and hands over to it otherwise.

### 3.1 Capacity

Every main loop runs while the remaining output room is at least the most one step can
write; the rest is the scalar code, which checks the room per character. So a too-small
`dst` gives `OUTPUT_BUFFER_TOO_SMALL` at an exact position, and the bounds checks of the
vector stores are discharged by the loop guards (no trap site).

## 4. Base64 policy (strict RFC 4648)

`opt` is simdutf's numbering: 0 standard with `=` padding, 1 URL-safe without padding,
2 standard without padding, 3 URL-safe with padding. Encoding writes RFC 4648 §4/§5 text.
Decoding accepts exactly the text encoding produces (one encoding per byte string, so
`decode(encode(b)) == b` and `encode(decode(t)) == t` for every accepted `t`):

- only the option's 64 characters, and `=` only as padding; no whitespace;
- padded options: length a multiple of 4, `=` exactly where the encoding puts it; unpadded
  options: no `=`, and the length is not 1 mod 4;
- the unused bits of the last group are zero.

simdutf is compared with `SIMDUTF_LAST_CHUNK_STRICT`, which is this policy for the
padded options **except** that simdutf skips ASCII whitespace (the WHATWG
forgiving-base64 rule); inputs with whitespace are a documented class in the differential
test. Its strict mode is documented to reject an unpadded final chunk ("error when the
last chunk is partial, 2 or 3 chars, and unpadded"), so the unpadded options are not
compared with simdutf. The Rust `base64` crate's `STANDARD`, `URL_SAFE_NO_PAD`,
`STANDARD_NO_PAD` and `URL_SAFE` engines implement this policy exactly and are compared
in every option, without exceptions on accept/reject.

## 5. What is proven, what is tested

**Proven** by the Clever kernel (`clever prove`, `proof by bv`, LRAT-checked, no `sorry`
and no trusted shortcut), in `src/laws.clv`:

- RFC 3629: each well-formed 1–4-byte sequence decodes to a scalar in its length's range,
  never a surrogate and never above U+10FFFF; each scalar encodes to the well-formed
  sequence of its length that decodes back; the scalar decoder's classification of a
  sequence agrees with the RFC 3629 grammar of §2 (accept iff well formed; the simdutf
  error code otherwise).
- The lane function of the Keiser–Lemire tables (the three `lookup16` and the
  continuation rule, written per lane as scalar code over the same tables) flags exactly
  the pairs of bytes that the RFC 3629 grammar rules out.
- UTF-16: every supplementary scalar splits into a high and a low surrogate in range and
  joins back; every high/low pair joins to a supplementary scalar.
- RFC 4648: both alphabets are bijections between 0..63 and their 64 characters, and
  every other byte decodes to "invalid"; the vector lane functions (Muła's encode offset
  table, the decode classification and offset tables) agree with the scalar tables on
  every input; `encoded_len` is RFC 4648's, 4⌈n/3⌉ padded and ⌈4n/3⌉ unpadded, for every `n` below 2^32 (proven for options 0 and 1; 2 and 3 take the same two formulas). That a decode writes exactly `decoded_len` bytes is tested, not proven.

**Tested**, not proven: that the vector loops compute what the scalar code computes (the
kernel does not translate vector code; `tests/tested_laws.txt` lists the laws run by
`clever test` instead), and the transcoders end to end: the differential test against
simdutf 9.4.0, simdutf8 0.1.5, `base64` 0.22.1 and `base64-simd` 0.8.0 and an
independent Python model, on generated and exhaustive inputs, under ASan/UBSan, and the
Wasm builds against the same model.

**Assumed**: the host obligations `clever header` lists (valid pointers, no overlap), and
that `lookup16` and the other primitives are what SPEC-v1 §7 says (the compiler's
translation validation checks the C and Wasm against them).

## 6. Builds

- `dist/clever_utf8.c` — `clever c --require-noabort` with `CLEVER_TV=strict`, one
  translation unit, no dependencies; `dist/clever_utf8.h` — `clever header`.
- `dist/clever_utf8.wasm` — `clever wasm --direct` (Clever's verified Wasm emitter,
  SIMD128 kept); `out/wasm/clever_utf8.llvm.wasm` — the LLVM route, for comparison.
- The compiler is pinned in `deps/clever` (`tools/pin_compiler.sh`).
