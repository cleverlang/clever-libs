# clever-zip

Zip archives (read and write) and gzip members (write, and multi-member read) in pure
CleverLang, for the browser (wasm) and C. Written to replace fflate's `zipSync`,
`unzipSync`, `gzipSync` and `gunzipSync` in clevertools.

- **Zip reading**: end record search (comment up to 64 KiB), zip64 end record and locator,
  zip64 extra fields, stored and deflate entries, data descriptors (with or without their
  signature, 32- or 64-bit sizes), the UTF-8 name flag, CRC-32 and size checks, the local
  header checked against the central one, and strict path confinement.
- **Zip writing**: stored or deflate per entry with a level, stored automatically when deflate
  would not shrink an entry, zip64 fields and the zip64 end record exactly when needed (sizes
  or offsets of 4 GiB and more, 65,535 entries and more), MS-DOS dates, UTF-8 names (flag
  set when a name is not ASCII), Unix modes 0644/0755.
- **gzip** (RFC 1952): one member written with MTIME, FNAME, FCOMMENT, FHCRC and the OS
  byte; every member of a file read and concatenated (FEXTRA, FNAME, FCOMMENT, FHCRC
  accepted), CRC-32 and ISIZE checked, no bytes after the last member.
- **Streaming-friendly, no hidden allocation**: an archive is written entry by entry, each
  piece into a buffer the caller gives, and read entry by entry; every workspace is the
  caller's (sizes from functions).
- **Every export `@noabort(strict)`**, 0 `unsafe`, no trap site left in the C or wasm builds.

The DEFLATE encoder and decoder and the CRC-32 are clever-png's (VENDORED.md lists the
source commit and what changed). Results against fflate 0.8.2 in Node: **unzip 1.8x to 2.5x
faster, zip 1.5x to 2.1x faster with smaller archives, at every level tested** (BENCHMARKS.md,
with the losses and the method).

## Files

| path | what |
|---|---|
| `dist/clever_zip.c`, `dist/clever_zip.h` | one C translation unit (`clever c`) and its header |
| `dist/clever_zip.wasm` | the LLVM route: `clever wasm --via-c`, clang -O3 -msimd128 (62 KB) |
| `dist/clever_zip.direct.wasm` | `clever wasm --direct`, Clever's verified wasm emitter (89 KB) |
| `src/zipread.clvr`, `src/zipwrite.clvr`, `src/gzip.clvr` | the formats |
| `src/fields.clvr` | header fields, zip64 sentinels, MS-DOS dates, the path rule, UTF-8 |
| `src/inflate.clvr`, `src/huffdec.clvr`, `src/deflate.clvr`, `src/huffenc.clvr`, `src/match.clvr`, `src/checksum.clvr` | DEFLATE and CRC-32 (from clever-png) |
| `src/laws.clvr` | laws over whole formats (round trips, reference CRC, path rule); `tests/unit/laws.clvr`: UTF-8 against the prelude |
| `tests/run.sh` | the gate |

## API (C ABI; every `&Bytes` is a pointer and a length)

Results are a value or an error: test with `clever_zip_is_error(r)`, read the code with
`clever_zip_error_code(r)` (table below).

### Reading an archive

```c
uint8_t st[64], info[128];                      // clever_zip_state_size(), clever_zip_info_size()
uint64_t count = clever_zip_open(zip, n, st, 64);          // entries, or an error
uint64_t pos = clever_zip_first(st, 64);
uint8_t *ws = malloc(clever_zip_inflate_ws_size());        // 22 KB
for (uint64_t i = 0; i < count; i++) {
  pos = clever_zip_next(zip, n, st, 64, pos, flags, info, 128);   // next header, or an error
  uint64_t usize = info_u64(info, 7);                       // see the slots below
  uint64_t r = clever_zip_extract(dst, cap, zip, n, info, 128, ws, wsn);  // usize, or an error
}
```

`flags` of `clever_zip_next`: 0, or 1 to skip the path rule (when the caller confines names
itself). `clever_zip_extract` needs `cap >= usize`; room past `usize` (1 KB is plenty) lets
the inflater's fast loop run to the end of the entry (what lies past `usize` is then
scratch). The entry's CRC-32 and size are checked; its name is in `zip` at the name offset.

`info`: 16 little-endian U64 slots.

| slot | field | slot | field |
|---:|---|---:|---|
| 0 | next central header | 8 | local header offset |
| 1 | name offset (in the archive) | 9 | data offset |
| 2 | name length | 10 | MS-DOS date << 16 \| time |
| 3 | method (0 stored, 8 deflate) | 11 | external attributes |
| 4 | general purpose flags (bit 11: UTF-8 name) | 12 | kind: 0 file, 1 directory, 2 symlink (Unix mode) |
| 5 | CRC-32 | 13, 14 | entry comment offset, length |
| 6 | compressed size | 15 | version made by |
| 7 | uncompressed size | | |

`st`: slot 0 entry count, 1 first central header, 2 central directory end, 3 and 4 the
archive comment's offset and length, 5 whether the zip64 end record was used.

**Strict rules** (each rejection has its code): the end record's comment must reach the last
byte (nothing after the archive); the central directory must end where the (zip64) end
record starts; one disk; no encryption (`45`); methods 0 and 8 only (`44`); version needed
at most 6.3 (`53`); a sentinel 0xFFFFFFFF needs its zip64 field (`50`); the local header's
method, name, and (without a data descriptor) CRC and sizes must equal the central header's
(`43`); a data descriptor must match (`51`); entry data must lie before the central
directory; a stored entry's sizes must be equal and a deflate stream must end exactly at the
compressed size (`47`); a directory holds no data. **Path rule** (`48`): a name must not be
empty, start with `/`, start with a drive (`C:`), contain NUL or `\`, or have a `..`
component (names such as `...`, `..a`, `./a` are fine). With the UTF-8 flag the name must be
UTF-8 (`49`).

**Data before the archive** (a self-extracting stub, or a zip appended to another file): offsets
are read as absolute, as Info-ZIP and Python's zipfile do. A self-extracting zip whose offsets
were adjusted for the stub (`zip -A`, which every common SFX tool does) opens; one whose
offsets still count from the start of the zip part is rejected.

Not checked: duplicate names, and entries whose data overlap (each entry's output is still
bounded by its declared size and checked against its CRC).

### Writing an archive

```c
uint8_t *ws = malloc(clever_zip_deflate_ws_size());       // 776 KB, reused for every entry
uint64_t off = 0;                                          // where the next entry starts
for each entry:                                            // cap >= clever_zip_entry_bound(len, name_len)
  r = clever_zip_write_entry(dst + off, cap, data, len, name, name_len, level, dos, off, 0, info_i, 128, ws, wsn);
  off += r;                                                // keep info_i (128 bytes) and the name
uint64_t cd = off;
for each entry:                                            // cap >= clever_zip_central_bound(name_len)
  off += clever_zip_write_central(dst + off, cap, name, name_len, info_i, 128);
off += clever_zip_write_end(dst + off, cap, count, cd, off - cd, comment, comment_len);
```

`level` 0..12 (0 stored; 1..9 calibrated against fflate's levels, 6 the usual default;
10..12 slower, for the last percent). `dos`: MS-DOS date << 16 | time
(`clever_zip_dos_pack(y, m, d, h, mi, s)` or `clever_zip_dos_from_unix(secs)`). The offset
argument is the entry's position in the archive (written to the central header). `flags`: 0,
or 1 to write names that break the path rule. A name ending in `/` is a directory (no data).
Each piece goes to its own buffer, so a caller can stream pieces out in order.

### gzip

```c
cap = clever_gzip_bound(n, name_len, comment_len);
r = clever_gzip_compress(dst, cap, src, n, level, mtime, name, name_len, comment, comment_len,
                         flags /* 1 = FHCRC | os << 8 */, ws, wsn);   // bytes, or an error
hint = clever_gzip_isize(src, n);                // the last member's ISIZE (untrusted hint)
r = clever_gunzip(dst, cap, src, n, ws, wsn);    // every member, concatenated; error 1 if cap is short
```

### Raw DEFLATE and helpers

`clever_zip_deflate_bound(n)`, `clever_zip_deflate(dst, src, level, ws)`,
`clever_zip_inflate(dst, src, ws)` (exact output size), `clever_zip_crc32(crc, src)`,
`clever_zip_path_check(name)`.

### From JavaScript

`bench-clevertools/bench-zip.mjs` has complete `cZip`, `cUnzip`, `cGzip` and `cGunzip`
functions over the wasm module with a bump allocator (`lib.mjs` `cmod`); the module has no
imports.

### Error codes

| code | meaning | code | meaning |
|---:|---|---:|---|
| 1 | the output does not fit the destination | 41 | malformed (zip64) end record or locator, or more than one disk |
| 2 | the workspace is too small | 42 | malformed or out-of-range central header |
| 3 | an argument out of range | 43 | local header malformed or unlike the central one |
| 12..23 | DEFLATE stream errors (zlib's verdicts) | 44 | method other than stored or deflate |
| 24 | truncated stream | 45 | encrypted entry |
| 26 | bytes after the end (gzip) | 46 | entry CRC-32 differs |
| 40 | no end of central directory record ends the data | 47 | entry size or stream length wrong |
| 48 | a name breaks the path rule | 49 | name or comment too long, or not UTF-8 with the flag |
| 50 | malformed extra field / missing zip64 field | 51 | data descriptor missing or different |
| 52 | entry count larger than the directory | 53 | version needed above 6.3 |
| 54 | a size beyond 2^62 | 60 | bad gzip header |
| 61 | gzip CRC-32 (or header CRC) differs | 62 | gzip ISIZE differs |

## Proofs and tests

`tests/run.sh` (README of each step at its top) runs: `clever prove` of every module; the
exports' `@noabort(strict)` obligations (`tests/noabort.expect`); no trap site in C or wasm;
CRC-32 against zlib; the inflater on zlib's streams; the encoder at levels 0..12 against
zlib; differential tests against Python's zipfile and gzip, Info-ZIP zip/unzip and the
system gzip, both ways (stored, deflate, zip64, data descriptors, pipes, 70,000 entries,
rejections); fuzzing under ASan/UBSan and against Python's zipfile; both wasm builds against
fflate both ways and byte for byte the native build; dist/ and clever.lock current.

Laws (`clever prove`): the zip32/zip64 field round trip and its range, 16/32-bit field
round trips, the MS-DOS date round trip, the gzip flag byte round trip, the error encoding,
and clever-png's table and packing laws. Tested (`clever test`, reasons in
`tests/tested_laws.txt`): the archive round trip (written then read: bytes, name, date, CRC,
sizes), the gzip round trip and header layout, CRC-32 against the bitwise definition and
under splitting, the path rule against its definition, UTF-8 against the prelude's
validator, DOS dates from any Unix time valid.
