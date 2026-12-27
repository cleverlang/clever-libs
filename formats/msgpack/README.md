# msgpack

A MessagePack codec in pure CleverLang. It encodes into a buffer you provide, decodes without
copying, and walks values with bounded depth. Every format of the
[specification](https://github.com/msgpack/msgpack/blob/master/spec.md) is supported, extensions
and timestamps included. No heap allocation, no recursion, no `unsafe`, no `extern`, no
capabilities. It ships as CleverLang source with a C header; native libraries, WebAssembly and
language packages are built by `tools/ffi/ship.py`.

**Preview.** Version 0.1.0, CleverLang 0.4.2, macOS arm64. Not on the package registry yet.

## Formats

| family | formats | encode | decode |
|---|---|---|---|
| nil, bool | nil, false, true | yes | yes |
| unsigned | positive fixint, uint 8/16/32/64 | smallest form | any form |
| signed | negative fixint, int 8/16/32/64 | smallest form (non-negative values as uint) | any form |
| float | float 32, float 64 | from raw bits | raw bits, NaN payloads kept |
| str | fixstr, str 8/16/32 | UTF-8 checked, or header only | span; UTF-8 checked by `get_str` and `validate` |
| bin | bin 8/16/32 | payload, or header only | span |
| array, map | fix, 16, 32 | header; you write the elements | header; elements follow |
| ext | fixext 1/2/4/8/16, ext 8/16/32 | type and payload | type and span; unknown types are opaque |
| timestamp | ext -1: 32, 64, 96 bit | form chosen by the specification's rule | all three |
| reserved | 0xc1 | never written | error MARKER |

## Install

**CleverLang.** Depend on the package's path in a clone of clever-libs:

```toml
[deps]
msgpack = { path = "../..", caps = [] }
```

**C and other hosts.** From the repository root, this builds the libraries, wasm and packages
into `dist/msgpack/`:

```sh
python3 tools/ffi/ship.py formats/msgpack
```

The header is `include/clever_msgpack.h`. For a C file, run `tools/dist.sh` in this directory and
take `out/dist/clever_msgpack.c`.

## Encode

The caller owns the buffer. Each `put*` writes at an offset and returns the number of bytes
written, or an error. A put is atomic: on error nothing is written, and bytes outside the
written range are never touched. Each has a matching `size*` export for measuring first.
Integers take the smallest form. `putStr` checks UTF-8; `putStrHeader` and `putBinHeader`
write only the header, for a payload you stream yourself. No canonical encoding is claimed:
map order is yours, and floats are written at the width you choose.

```clever
// {"id": 7, "tags": ["a", "b"]} into `out`: the length, or the first error.
fun encode(out: &mut Bytes): U64 {
  var at = 0u64
  var r = putMap(out, at, 2u64)
  if (isError(r)) { return r }; at = at +% r
  r = putStr(out, at, b"id")
  if (isError(r)) { return r }; at = at +% r
  r = putUint(out, at, 7u64)
  if (isError(r)) { return r }; at = at +% r
  r = putStr(out, at, b"tags")
  if (isError(r)) { return r }; at = at +% r
  r = putArray(out, at, 2u64)
  if (isError(r)) { return r }; at = at +% r
  r = putStr(out, at, b"a")
  if (isError(r)) { return r }; at = at +% r
  r = putStr(out, at, b"b")
  if (isError(r)) { return r }
  at +% r
}
```

## Decode

`next(src, pos, tok)` reads one item and returns the position after it. `tok` is four words:
kind, value (number bits, bool, payload length or element count), payload offset, extension
type. After a str, bin or ext the position is past the payload; after an array or map header it
is at the first element. Spans point into `src`, so they are valid while `src` is unchanged.
A negative integer has kind `K_INT`, any other integer `K_UINT`, whatever its wire form.
`next` does **not** check UTF-8.

Typed getters (`get_nil`, `get_bool`, `get_uint`, `get_int`, `get_f32`, `get_f64`, `get_str`,
`get_bin`, `get_array`, `get_map`, `get_ext`, `get_timestamp`) return TYPE for another family.
The integer getters accept any integer form and return RANGE when the value does not fit.
`get_f64` does not accept a float 32. In CleverLang the scalar, array and map getters are
`getWord` with a kind, str and bin are `getSpan`, and the integers are `getInteger`.

Check untrusted input first, then read it:

```clever
  // untrusted input: check it whole, with limits, before reading it
  if (validate(msg, 0u64, 16u64, 1000u64, 1u64) != n) { return 2u8 }

  var word = [0u64; 1]
  val id = find(msg, 0u64, b"id")
  if (isError(id) || isError(getInteger(msg, id, false, word)) || word[0u64] != 7u64) { return 3u8 }

  // every item of the array under "tags", by cursor
  var tok = [0u64; 4]
  var p = find(msg, 0u64, b"tags")
  p = next(msg, p, tok)
  if (isError(p) || tok[0u64] != K_ARRAY) { return 4u8 }
  for (i in 0u64 until tok[1u64]) {
    var item = [0u64; 4]
    p = next(msg, p, item)
    if (isError(p)) { return 5u8 }
  }
  if (p != n) { return 6u8 }
```

## Nested values

`skip(src, pos, maxDepth)` steps over one value of any shape with a fixed stack:

```clever
// Is the span of `src` equal to `key`? Spans point into the input: nothing is copied.
fun isKey(src: &Bytes, off: U64, len: U64, key: &Bytes): Bool {
  if (off > src.len || len > src.len - off) { return false }
  same(src.sub(off, len), key)
}
fun same(a: &Bytes, b: &Bytes): Bool = a == b

// The position of the value under the string `key` in the map at `pos`, or an error: TYPE when
// there is no map there, a key is not a str, or no key matches.
fun find(src: &Bytes, pos: U64, key: &Bytes): U64 {
  var word = [0u64; 1]
  var p = getWord(src, pos, K_MAP, word)
  if (isError(p)) { return p }
  var span = [0u64; 2]
  for (i in 0u64 until word[0u64]) {
    val v = getSpan(src, p, K_STR, span)
    if (isError(v)) { return v }
    if (isKey(src, span[0u64], span[1u64], key)) { return v }
    p = skip(src, v, 64u64)   // over the value, however deeply it nests
    if (isError(p)) { return p }
  }
  err(E_TYPE, pos)
}
```

Duplicate map keys are not detected and never dropped: entries arrive in the order written, and
the lookup above returns the first.

## C

```c
    /* each put returns the bytes written, or an error and writes nothing */
    w = clever_msgpack_put_array(buf, sizeof buf, at, 2);
    if (clever_msgpack_is_error(w)) return 1;
    at += w;
    w = clever_msgpack_put_int(buf, sizeof buf, at, -300);
    if (clever_msgpack_is_error(w)) return 1;
    at += w;
    w = clever_msgpack_put_str(buf, sizeof buf, at, (const uint8_t *)"hi", 2);
    if (clever_msgpack_is_error(w)) return 1;
    at += w;

    /* each get returns the position after the value; spans point into the input */
    uint64_t p = clever_msgpack_get_array(buf, at, 0, out, 4);
    if (clever_msgpack_is_error(p) || out[0] != 2) return 1;
    p = clever_msgpack_get_int(buf, at, p, out, 4);
    if (clever_msgpack_is_error(p)) return 1;
    printf("%lld\n", (long long)(int64_t)out[0]);
    p = clever_msgpack_get_str(buf, at, p, out, 4);
    if (clever_msgpack_is_error(p)) return 1;
    printf("%.*s\n", (int)out[1], (const char *)buf + out[0]);

    uint64_t r = clever_msgpack_get_int(buf, at, 0, out, 4);
    printf("error %llu at %llu\n", (unsigned long long)clever_msgpack_error_code(r),
           (unsigned long long)clever_msgpack_error_pos(r));
```

## Errors

A result below 2^63 is success. Otherwise it is `2^63 | code << 48 | offset`. Decoding reports
the start of the item in error; encoding reports the offset you asked to write at. Codes are
stable.

| code | name | meaning |
|---|---|---|
| 1 | TRUNCATED | more input could make it valid (exceptions below) |
| 2 | MARKER | the byte 0xc1 |
| 3 | TYPE | a typed getter met another family |
| 4 | OUTPUT | output buffer or result slice too small |
| 5 | RANGE | integer does not fit the requested type |
| 6 | LENGTH | length or count the wire format cannot represent |
| 7 | UTF8 | str that is not UTF-8 |
| 8 | TOO_LARGE | input, buffer or value beyond 2^31-1 bytes |
| 9 | DEPTH | containers nested beyond the limit |
| 10 | COUNT | container over the count limit |
| 11 | TIMESTAMP | malformed timestamp |
| 12 | CONFIG | limit too high or unknown flag |
| 13 | TRAILING | bytes after the value |

TRUNCATED is returned in three cases where no continuation can help: a cut-short str whose bytes
present are already not UTF-8, a cut-short timestamp that is already malformed, and a typed
getter on a cut-short item of another family.

```clever
  // an error names a code and the offset of the item
  if (n < 3u64) { return 7u8 }
  val cut = validate(msg.sub(0u64, 3u64), 0u64, 16u64, 1000u64, 1u64)
  if (errCode(cut) != E_TRUNCATED || errPos(cut) != 1u64) { return 7u8 }
```

## Limits

- Input and output buffers: at most 2^31-1 bytes.
- `skip(src, pos, maxDepth)`: at most `maxDepth` containers open at once, up to 128; 0 allows
  scalars only. 64 is a reasonable default.
- `validate(src, pos, maxDepth, maxCount, flags)`: also checks UTF-8, timestamps and that no
  array or map holds more than `maxCount` elements (map: entries). Flag 1 rejects bytes after
  the value, flag 2 skips the UTF-8 check.
- `skip` and `validate` take time linear in the bytes they read. A large element count costs
  nothing by itself: each element needs at least one byte of input.

## Verification

**Proven by the Clever kernel** (53 laws in `src/laws.clvr`, about pure functions of words):
big-endian split and join are inverses; the smallest form and its size are chosen; every integer
header round-trips; every marker is classified and each header's marker decodes to its family
and length; the decoder's fast paths agree with its general path; timestamp packing and form
selection; size arithmetic and cursor advance do not wrap; the UTF-8 lane function matches the
grammar.

**Enforced by the compiler:** all 46 exports are `@noabort(strict)`: no trap site, no
out-of-bounds access, no heap allocation. Loops with a `decreases` measure are accepted as
terminating. The WebAssembly module has no imports. It does contain `unreachable` instructions
(stack-bound checks and fillers), so the claim is "0 trap sites per `clever checks`", not
"no unreachable".

**Tested, not proven:** everything about buffers, including round trips, that bytes outside the
output range are preserved, and that `skip` agrees with traversal by `next` (nine `clever test`
properties); byte vectors written from the specification and every prefix of them; differential
tests against an independent Python model, Python `msgpack`, Rust `rmp`/`rmp-serde` and
`@msgpack/msgpack`; fuzzing of the C under ASan and UBSan; planted bugs; C, Python, Rust and
wasm hosts. Run `tests/run.sh`, or `tests/run.sh --full`.

**Not verified:** Linux libraries were built but not run; no platform other than macOS arm64 and
wasm under Node was run; the compiler and clang are trusted; there has been no external review.

## FFI

Exports are named `clever_msgpack_*` (`src/api.clvr`). A buffer is a pointer and a length;
results are written to a caller's array of `uint64_t`; signed values are two's complement.

- On the C route, compile `clever_msgpack.c` and code that includes the header as **separate translation
  units**. `clever header` and `clever c` 0.4.2 declare some parameter types differently.
- `put_ext` takes the type as `int8_t`; only its low byte is used.
- Floats cross as raw bits (`uint32_t`, `uint64_t`); `put_bool` takes a `uint8_t`.
- `ffi.toml` drives `tools/ffi/ship.py`. The generated Python, Rust, Go and Swift scaffolds build
  on macOS arm64. They expose the raw ABI; there are no hand-written wrappers.
- The generated npm wasm loader uses `fetch`, which does not load `file:` URLs in Node: Node code
  should read the wasm file itself.

## Performance

Apple M4, against Rust `rmp` with caller buffers (no LTO: this library is called, rmp is
inlined; cross-language LTO does not inline `next` unless forced). Details, method and ranges: [BENCHMARKS.md](BENCHMARKS.md).

| operation | time of this library / rmp's, over 11 workloads (below 1 is faster) |
|---|---|
| encode | 0.11 to 1.09; slower on small scalars (1.09) and nested maps (1.02) |
| decode (`next` loop) | 0.82 to 1.78 except large str and bin, 4.5 to 5.0 (about 6.5 ns an item more) |
| decode (typed getters) | 0.10 to 0.94 where measured, except wide array (1.3) and large binary (3.6) |
| skip | 0.00 to 0.80, except large binary (2.2) |
| validate | 0.11 to 0.88, except large binary (2.3) |

`skip` and `validate` are compared with `rmp_serde`'s `IgnoredAny`, which is not the same work.

## Limitations

- No allocating or object-building API, and no schema or derive support.
- A value that spans several buffers cannot be decoded incrementally; TRUNCATED says to read more
  and start the value again.
- Containers are written as a header followed by your elements; the count is not checked against
  what you write.
- Arrays of more than 2^31-1 bytes and nesting beyond 128 are rejected.

Design: [docs/DESIGN.md](docs/DESIGN.md). Measurements: [BENCHMARKS.md](BENCHMARKS.md).
License: Apache-2.0 WITH LLVM-exception, the repository's. Attribution: [NOTICE](NOTICE).
