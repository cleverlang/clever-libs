# clever-proto: design

A proto3 codec written in Clever: the wire format, a decoder and an encoder generated from
`.proto` files, and the schema compiler that generates them. Every export is
`@noabort(strict)`: no input makes it trap, nothing allocates, nothing calls the host. The
sources hold no `unsafe`.

## 1. Interface

`src/api.clvr` is the package's entry: `src/api.in` (schema-independent, by hand) and, for each
root message M, what `tools/protoc_clever.py` generates.

| export | result |
|---|---|
| `clever_proto_decode_M(src, arena)` | the arena words used (the root record is at word 1), or an error |
| `clever_proto_encode_M(dst, text, arena, root)` | where the message starts: it is `dst[result ..]`; or an error |
| `clever_proto_arena_bound_M(n)` | arena words that any message of `n` bytes fits in |
| `clever_proto_varint_decode(src, out)`, `_varint_encode(dst, src)`, `_varint_size(v)` | runs of varints |
| `clever_proto_zigzag32/64`, `_unzigzag32/64` | ZigZag |
| `clever_proto_wire_validate(src)` | `src.len` if it is a well-formed message of some schema, or an error |
| `clever_proto_utf8_valid(src)` | UTF-8 (RFC 3629) |
| `clever_proto_is_error(r)`, `_error_code(r)`, `_error_pos(r)` | read a result |

A result below 2^63 is a value; an error is `2^63 | code << 48 | pos` (`src/errors.clvr`):

| code | name | |
|---|---|---|
| 1 | TRUNCATED | a field runs past the end of its message |
| 2 | VARINT | a varint of more than 10 bytes, or a length prefix of more than 5 |
| 3 | TAG | field number 0, wire type 6 or 7, more than 5 bytes or 32 bits |
| 4 | GROUP | an end-group tag without its start, or of another field |
| 5 | UTF8 | a string field that is not UTF-8 |
| 6 | DEPTH | more than 100 nested messages and groups |
| 7 | ARENA | the arena is too small |
| 8 | TOO_LARGE | an input, output or arena of 2^31 elements or more |
| 9 | PACKED | packed fixed-width values that do not divide the length |
| 10 | OUTPUT | `dst` is too small |
| 11 | RECORD | (encode) an index or span that is not in the arena or text |

An input with several faults gets the code of one of them.

`encode` fills `dst` from its end (§5). It needs up to 32 bytes more than the message (`SLACK`):
room of the encoded size + 32 always suffices. `arena_bound` is a worst case over hostile input
(tens of words per byte, for a message that is all empty submessages); a caller can start with
far less, and double on ARENA.

## 2. What is accepted

The proto3 binary format. Where decoders have a choice:

- **Varints**: up to 10 bytes, minimal or not; the value is taken mod 2^64, then truncated to
  the field's width (`int32`, `uint32`, `sint32`, enums: 32 bits; `bool`: not zero).
- **Length prefixes**: up to 5 bytes. **Tags**: up to 5 bytes and 32 bits, the field number not 0.
- **Wire type 6 and 7** are errors. **Groups** (3, 4) are skipped as unknown fields, checked as
  any field, and must match; a known field number does not make a group anything but unknown.
- **A known field with another wire type** is an unknown field, except that a repeated scalar
  is read packed or not, whatever its declaration says, and the two may mix.
- **Unknown fields** are checked and dropped: they are not written back.
- **Enums** are open. **Strings** must be UTF-8, on decode and on encode.
- **Last value wins** for singular scalars and strings; a singular submessage that appears again
  merges; setting a oneof member clears the others, and the same submessage member again merges.
- **Depth**: 100 nested messages and groups together are accepted, 101 are not.

**Deterministic encoding**: fields in field-number order, minimal varints, repeated scalars
packed unless `[packed = false]`, implicit-presence fields left out when zero (floats by their
bits: -0.0 is written). One arena gives one byte string.

Not supported (the schema compiler refuses them): proto2, editions, `map`, groups, extensions,
`import`, services.

## 3. Varints (`src/varint.clvr`, `src/batch.clvr`)

A varint is read from the 8 bytes at its start: `~w & 0x80..80` has a bit for each byte that
ends one; the lowest gives the length, `stop ^ (stop - 1)` keeps the varint's bytes, and three
mask-and-shift steps (`compact7`) pack seven bits a byte. A varint of 9 or 10 bytes takes the
next 2 bytes as well. Encoding is the inverse (`spread7`, the size by count of leading zeros,
continuation bits by a mask). No loop, and no branch per byte.

Packed fields and `varint_decode` read 64 bytes at a time: a bit mask of the bytes that end a
varint gives every varint's position without waiting for the length of the one before. 64
one-byte values in a row are widened together. Each conversion (as is, 32 bits, ZigZag, bool)
has its own copy of the loops (`module Pack`). A run of at most 64 bytes with 64 readable, which
is most runs, takes one mask: it counts the run and finds every end in it (`packShort`), so
nothing is read twice and there is no loop whose length depends on the bytes.

## 4. Records and the arena (`src/wire.clvr`)

A decoded message is a *record*: consecutive 64-bit words in the caller's arena.

| field | words |
|---|---|
| integer, bool, enum | the value; 32-bit types in the low half |
| float, double | the bits |
| string, bytes | a span of the input, `offset \| length << 32` (zero copy) |
| message | the arena index of its record, 0 when absent |
| repeated | two: `count \| capacity << 32`, and the arena index of the elements (a word each) |
| oneof | two: the number of the field that is set (0: none), and its value |
| `optional` scalar | as above, and a bit in the record's first word(s) |

`include/clever_proto_schemas.h` has every offset. The arena only grows. An array that is the last
thing in it grows in place; otherwise it doubles and moves. Because arrays can move, a message
merged with a later occurrence of itself, and packed and unpacked pieces of a field with other
fields between them, need no second pass.

## 5. The generated code (`tools/protoc_clever.py` → `src/schemas.clvr`)

`dec_M(b, a, p, end, rec, top, depth)` merges `b[p .. end)` into the record at `rec` and returns
the new top of the arena. One loop: read the tag; for wire types 0 and 2 read the varint and
check the length against `end`; then one `when` on the tag, which clang makes a jump table. A
load near the end of the input goes through `ldTail`, which reads zeros past it; a value that
took any of those ends past `end` and is TRUNCATED. The singular varint, string and bytes fields
whose tag is one byte do not have an arm each: a table with a word per tag (`FLAT_M`) says where
the value goes and how it is converted, and they share two arms. Which optional fields are
present is what a branch predictor cannot know, and a jump table asks it for every field. A message with more than 24 arms keeps its
scalar fields in functions of 14, so that the compiler's fact engine can finish each.

`enc_M(dst, b, a, rec, o, depth)` writes the record's fields before `dst[o]`, last field first,
and returns the new `o`. A submessage's length is known when its prefix is written, so there is
no size pass. Integers are written as whole words, right-aligned: the bytes below a word's
meaningful part are where the next field goes. For the same reason as in the decoder, a varint
field that is left out when zero is always written, and only `o` depends on its value
(`putOptVar`); a tag and a one-byte varint are one store. A message of more than 24 fields has
runs of those fields in functions of their own.

Strings are checked on both sides. ASCII of less than 64 bytes with 64 readable, nearly every
string, is one test that does not branch on the length (`ascii64`).

Recursive message types recurse, on a depth that decreases (the compiler checks the measure).
Group skipping uses a stack of 128 field numbers.

## 6. Total on untrusted input

Both untrusted inputs count: the wire bytes, and the arena given to `encode` (a caller may have
built it by hand, or corrupted it: every index and span is compared before use, and cycles end
at the depth limit or the end of `dst`).

- `clever prove` proves `@noabort(strict)` for all exports (`tests/noabort.expect`), which means:
  no trap site after optimization, no allocation, no stack check, no host call. What that rests
  on is the compiler's (cleverlang SPEC-v3 §4.3).
- `tools/sites.py` finds no trap site for C or for wasm.
- `out/dist/clever_proto.c` holds no `__builtin_trap`, `clv_trap` or `abort`; `out/dist/clever_proto.wasm`
  no `unreachable` and no import. (`tools/dist.sh` takes the general explanation of traps out of
  the banner comment the compiler prints in every C file, so that a plain `grep` says so too. The
  wasm is the compiler's LLVM route: its direct emitter ends each function with an `unreachable`
  after the last `return`.)
- `CLEVER_TV=strict`: the optimizer's output is translation-validated.

## 7. What is proven, what is tested

**Proven** by the Clever kernel (`clever prove src/laws.clvr`: bit-blasting, a SAT solver, an LRAT
certificate the kernel checks):

| laws | what |
|---|---|
| `varint_decode_len`, `_len_bounds`, `varint_overlong_rejected` | the length (1..10) is the encoding's definition, byte by byte; 0, a rejection, exactly for ten continuation bytes |
| `varint_decode_value_1` .. `_10`, `varint_decode_two` | for each length, the value is the definition's |
| `varint_size_*` | the size is the least n with v < 2^(7n), in 1..10 (1..5 for 32 bits) |
| `varint_encode_byte_*`, `varint_encode_len_*` | every byte written; they are one varint of n bytes, minimal |
| `varint_roundtrip_short`, `varval8_is_compact_kept`, `varint_kept_1` .. `_8`, `varint_tail_zero` | decode(encode(v)) == v for 1 to 8 bytes, in four steps that compose by substitution (the composition itself is not a kernel theorem; it is tested) |
| `varint_roundtrip_long`, `_long_len`, `varint32_roundtrip`, `spread_compact`, `compact_spread` | the same for 9 and 10 bytes; the bit packing is a bijection |
| `zigzag*`, `sext32_*` | ZigZag is a bijection, both ways, and the definition; sign extension |
| `tag_*` | pack and unpack are inverse; field 0, wire types 6 and 7 and more than 32 bits are rejected; a tag's length and value |
| `fixed64_*`, `fixed32_roundtrip` | little-endian split and join |
| `cursor_*`, `writer_room` | positions do not wrap, always advance, stay inside |
| `span_fields`, `header_push`, `err_roundtrip`, `count_not_error` | the words of a record and of a result |
| `flat_*` | the conversion that the fields of one arm share is each field's own |
| `short_ascii`, `utf8_pair_rules`, `utf8_two_conts`, `utf8_lane` | the short string test; the lane function of the UTF-8 tables against RFC 3629 |

The bit-count primitives are outside the kernel's bit-blaster. The laws take them from
definitions (`tzRef`, `lzRef`), and `src/tested.clvr` tests that `ctz` and `clz` are those
(`clever test`, `tests/tested_laws.txt`). The round trip of 1 to 8 bytes is in
steps because the whole of it is too large to bit-blast. The little-endian laws are about the
definition of `loadLe64`/`storeLe64`, which the compiler implements.

**Tested**, not proven: everything above words. The loops, the dispatch, the arena, merging, the
encoder, and the vector code as a whole:

- `tests/vectors.py`: 2,219 vectors with expected bytes or error codes written out, in the
  categories of the binary section of protobuf's conformance suite. They are this repository's
  own, over its own messages; the suite's own runner and files were not run (its test message
  needs `map` and `import`).
- `tests/difftest.py`: random valid and malformed messages (`tests/gen.py`) against an
  independent model (`tests/model.py`), C++ protobuf 36.2, upb and prost 0.14.6: Clever gives the
  model's answer on every input, and the references' on every input they agree on. Every accepted
  message's fields are compared one by one with the C++ message's by reflection
  (`tests/c/fields.h`); every decode is repeated in an arena of exactly the words used and in
  smaller ones, and every encode in short outputs. Natively, under ASan and UBSan, and in wasm.
- `tests/c/fuzz.cpp`: ASan/UBSan fuzzing in process, with fixed-point and C++ re-read checks, and
  corrupted arenas for the encoder.
- `tests/c/utf8.c`: 65 million strings against RFC 3629's table, all of 1 to 3 bytes.
- `tests/mutants.py`: 49 planted bugs, all caught.

`tests/run.sh --full` runs all of it.

**Assumed**: the host obligations `clever header` lists (valid pointers, no overlap).

## 8. Lessons

- **`!(a && b)` in an early return hides its facts after inlining.** `if (!a || !b) return` keeps them.
- **`inline fun` helpers are checked again at every use**; in a function with a hundred uses the
  fact engine runs out of budget. As plain functions they are proven once, and clang inlines them.
- **One varint read before the dispatch**, not one in every arm, halved the C.
- **A shared loop with a mode argument is not specialized**; parametric modules are (10% on packed decode).
- **Mispredicted branches were the profile.** It was flat, about 25 cycles a field, on data where
  presence and lengths are random. Every gain of December 2026 but one came from taking such a
  branch out (PROGRESS.md at the repository's root); making code shorter mostly did nothing. But not every such
  branch: writing the elements of a packed field without one gained 4% on one message and lost 40%
  on another, whose lengths a predictor learns.
- **`laneMask` of 64 lanes is four moves and three inserts on AVX2.** To test, compare lanes and
  use `anyNonZero`; take the mask only for its bits.
- **`proof by bv` is sensitive to form**: a variable shift of a variable shift passes 6 GB; a
  priority chain of constant shifts takes 80 MB. A law per length class is worth ten general ones.
