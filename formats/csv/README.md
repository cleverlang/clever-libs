# clever-csv

A CSV (RFC 4180) indexer, validator, parser and writer in CleverLang. It reads 64 bytes at a time,
keeps every field where it is in the input, and comes as a CleverLang package, a native library with a
plain C ABI, a WebAssembly module without imports, and bindings for
[Python, Rust, JavaScript, Java, Go and Swift](#other-languages).

- **Fast.** On one core of an Apple M5 Max a 50 MB file is validated at 9 GB/s, parsed into a table
  at 4 GB/s and written again at 4 GB/s; its tape is made at 35 GB/s on all cores. It is faster than
  Rust's `csv` 1.4.0 in every cell of [BENCHMARKS.md](BENCHMARKS.md). The `simd-csv` crate is faster
  in a few: reading record by record, and files of very long fields.
- **Total on untrusted input.** The engine (`src/core`, `src/engine.clvr`) allocates nothing. All 12
  exports are `@noabort(strict)`: proven free of traps, with no trap site and no trap call left. A buffer that is too short is an answer, never a write past it. There is no `unsafe` and no
  `extern`.
- **Laws about the code that runs.** The kernel proves that the bitmask formulas of a block take
  exactly the steps of the byte-at-a-time grammar: the state at every byte, the ends of fields, the
  bytes that strict CSV refuses, and which fields hold a doubled quote.
- **Exact errors.** A failure has its kind, byte offset, record and field.
- **Strict unless told otherwise.** A quote inside an unquoted field, a byte after a closing quote,
  records of different widths and a quote that is never closed are errors. The first two are let
  through by `lenient`, the third by `flexible`, the last by nothing.

```toml
[deps]
csv = { path = "../clever-libs/formats/csv", caps = [] }
```

## Reading

`parse` gives a `Table`: the input and four bytes a field. `get` copies a field out; `fieldSlice`
lends it to a function, without a copy.

```clever
package reading

import csv.*

fun main(io: Io): U8 {
  val input = b"name,born,score\r\nAda,1815,9.5\r\n\"Grace \"\"G\"\" Hopper\",1906,\"8,25\"\r\n"
  val table = parseWith(input, parseConfig().copy(hasHeader = true))!!
  val born = table.requireColumn(b"born")!!
  val name = table.get(1u64, 0u64)!!
  val year = table.getI64(0u64, born)!!
  val score = table.getF64(0u64, 2u64)!!
  // the bytes of the field in the input, not a copy
  val comma = table.fieldSlice(1u64, 2u64) { f -> if (f[1u64] == 44u8) { 1u64 } else { 0u64 } }!!
  if (table.rowCount() == 2u64 && name == b"Grace \"G\" Hopper" && year == 1815i64 && score == 9.5 &&
      comma == 1u64) { 0u8 } else { 1u8 }
}
```

CleverLang has no returned borrows, so `fieldSlice` cannot hand out a slice: it calls a function
that answers a `U64`. `fieldSpan` gives the offset and length in `Table.input()` instead. A field
that holds doubled quotes is decoded when it is asked for, every time; `fieldSlice` then lends a
copy, and `Span.escaped` says so.

An error is a value:

```clever
package errors

import csv.*

fun main(io: Io): U8 {
  val got = parse(b"a,b\n1,\"2\"x\n")
  when (got) {
    is Ok -> 1u8
    is Err -> if (got.error.kind == ErrorKind.InvalidAfterQuote && got.error.offset == 9u64 &&
                  got.error.row == 1u64 && got.error.column == 1u64) { 0u8 } else { 1u8 }
  }
}
```

A `Reader` gives one record at a time of an input in memory. A `ChunkReader` takes the input in
pieces of any size, cut anywhere, so a file may be larger than memory: it holds the last piece and
the record that is not complete yet.

```clever
package pieces

import csv.*

fun main(io: Io): U8 {
  var reader = chunkReader(parseConfig())!!
  var rec = record()
  var sum = 0i64
  // cut in the middle of a number, a CR LF and a doubled quote
  for (piece in 0u64 until 4u64) {
    if (piece == 0u64) { reader.feed(b"1,a\r\n2")!! }
    if (piece == 1u64) { reader.feed(b"0,b\r")!! }
    if (piece == 2u64) { reader.feed(b"\n300,\"c\"")!! }
    if (piece == 3u64) { reader.feed(b"\"d\"\r\n")!! }
    if (piece == 3u64) { reader.finish() }
    // every record that is complete now
    for (turn in 0u64 until 100u64) {
      if (!reader.next(rec)!!) { break }
      sum = sum + rec.getI64(0u64)!!
    }
  }
  if (sum == 321i64) { 0u8 } else { 1u8 }
}
```

`parseParallel` and `parseOwnedParallel` use all cores and give the same table and the same errors.
They help from about a megabyte on; what is flexible, lenient where it matters, malformed or limited
in field length is parsed on one core after all. A program that contains a call of them gets the
allocator for threads in all of its code, which makes `get` about twice as slow.

## Writing

```clever
package writing

import csv.*

fun main(io: Io): U8 {
  // a table goes out with another delimiter, without building rows
  val table = parse(b"id,note\r\n1,\"a, \"\"b\"\"\"\r\n")!!
  val tabs = table.serialize(writeConfig().copy(delimiter = 9u8, lineEnding = LineEnding.Lf))!!
  // rows that the program made; a cell that a spreadsheet would run gets a ' before it
  var rows = Buf<Buf<Bytes>>()
  var row = Buf<Bytes>()
  row.push(b"=1+1")
  row.push(b"")
  rows.push(row)
  val safe = serializeWith(rows, writeConfig().copy(formulas = FormulaPolicy.Prefix))!!
  if (tabs == b"id\tnote\n1\t\"a, \"\"b\"\"\"\n" && safe == b"'=1+1,\r\n") { 0u8 } else { 1u8 }
}
```

A field is quoted when it holds the delimiter, a quote, CR or LF, when it is empty and alone in its
record, when it begins with the bytes of a BOM, or always with `quoteAll`. A call that fails writes
nothing.

## The engine, for callers that bring the buffers

`csvIndex` writes the tape: for each field the offset of the byte that ends it, as a `U32`, with the
top bit set when the field has to be unescaped. The same functions are the C ABI (`clever_csv_*`).
There is no C to compile: the library is made by direct LLVM (`clever c --llvm`, `opt`, `llc`), and only
its header, [include/clever_csv.h](include/clever_csv.h), is in git.

```sh
tools/dist.sh        # out/dist: libclever_csv.a, .dylib or .so, clever_csv.h, two Wasm modules
cc -Iinclude app.c out/dist/libclever_csv.a -o app
```

With `-Lout/dist -lclever_csv` the linker takes the shared library, which the program then has to find
when it starts (`-Wl,-rpath,..`). For other machines, and as packages:
`python3 tools/ffi/ship.py formats/csv` in the root of the repository.

```c
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "clever_csv.h"

int main(void) {
  const char *text = "a,\"b \"\"c\"\"\"\r\nd,e\r\n";
  const uint8_t *in = (const uint8_t *)text;
  uint64_t n = strlen(text), room = clever_csv_index_size(n), info[8];
  uint32_t *ends = malloc(4 * room);
  /* 8: skip a BOM; no limits; info: fields, records, width, offset of the first record, .. */
  uint32_t code = clever_csv_index(in, n, ',', 8, NULL, 0, ends, room, NULL, 0, info, 8);
  assert(code == 0 && info[0] == 4 && info[1] == 2 && info[2] == 2);
  uint64_t span[3];
  uint8_t field[64];
  assert(clever_csv_field(in, n, ends, info[0], info[3], 8, 1, 1, span, 3) && span[2] == 1);
  uint64_t len = clever_csv_unescape_field(in + span[0], span[1], field, sizeof field);
  assert(len == 5 && memcmp(field, "b \"c\"", 5) == 0);
  free(ends);
  return 0;
}
```

| CleverLang | C | |
|---|---|---|
| `csvIndexSize`, `csvIndex` | `clever_csv_index_size`, `clever_csv_index` | the tape of an input |
| `csvValidate` | `clever_csv_validate` | the same checks without a tape |
| `csvScanRow` | `clever_csv_scan_row` | the tape of one record, for streams |
| `csvField`, `csvUnescapeField` | `clever_csv_field`, `clever_csv_unescape_field` | one field |
| `csvFieldSize`, `csvWriteField` | `clever_csv_field_size`, `clever_csv_write_field` | write one field |
| `csvSerializedSize`, `csvWriteTable` | `clever_csv_serialized_size`, `clever_csv_write_table` | write a tape |
| `csvWorkSize`, `csvIndexParallel` | `clever_csv_work_size`, `clever_csv_index_parallel` | the tape, on all cores |

The parallel pair is in `src/abi_parallel.clvr`, not in the library: it needs the threads of the
compiler's runtime (`runtime/clever_rt.c`). The flags and answers are the constants at the top of
[src/engine.clvr](src/engine.clvr).

`clever_csv.simd.wasm` (SIMD128) and `clever_csv.wasm` (without) have no imports;
[wasm/clever_csv.mjs](wasm/clever_csv.mjs) is a small wrapper for them.

## Other languages

Each of the bindings has `validate`, `parse` to a table with `get(row, column)`, `unescape` and
`writeField`, in the manner of its language, with the options and the exact errors of the engine. They
are over the library of `tools/dist.sh`, or the one that `tools/ffi/ship.py` puts in a package.

| | | |
|---|---|---|
| Python | [bindings/python](bindings/python/clever_csv/__init__.py) | `clever_csv.parse(b"a,b\n").get(0, 1)`; typed, `ctypes` |
| Rust | [bindings/rust](bindings/rust/src/lib.rs) | `clever_csv::Table::parse(b"a,b\n")?.get(0, 1)`; borrows from the input |
| JavaScript | [bindings/js](bindings/js/index.mjs) | `import { parse } from "@cleverlang/csv"`; Wasm, with types |
| Java 22 | [bindings/java](bindings/java/src/main/java/dev/cleverlang/csv/CleverCsv.java) | `CleverCsv.parse(bytes).get(0, 1)`; `java.lang.foreign`, no JNI |
| Go | [bindings/go](bindings/go/clevercsv.go) | `t, err := clevercsv.Parse(data)`, `t.Get(0, 1)`; cgo |
| Swift | [bindings/swift](bindings/swift/Sources/CleverCsv/CleverCsv.swift) | `try Csv.parse(bytes).get(0, 1)` |

Python and Java take the path of the shared library from `CLEVER_CSV_LIB`, Rust the directory of the
static one from `CLEVER_CSV_LIB_DIR`; Go and Swift are told with `CGO_LDFLAGS=-L..` and `-Xlinker -L..`.

## Options, errors, functions

`ParseConfig`: `delimiter` (any ASCII byte but a quote, CR and LF), `hasHeader`, `lenient`, `flexible`,
`skipBlankLines`, `skipBom` (on), `requireUtf8`, `maxFieldBytes`, `maxColumns`, `maxRecords`.
`WriteConfig`: `delimiter`, `lineEnding` (CR LF), `quoteAll`, `formulas` (`Keep`, `Reject`, `Prefix`).
CR, LF and CR LF all end a record.

`CsvError(kind, offset, row, column)` counts from 0; the header is record 0. The kinds are listed with
the meaning of their numbers in [src/error.clvr](src/error.clvr). In `Table` and `Reader` bytes that
are not UTF-8, wherever they are, come before any other error; a `ChunkReader` reports what it meets
first.

| | |
|---|---|
| read | `parse`, `parseWith`, `parseOwned` (takes the input, no copy), `parseParallel`, `parseOwnedParallel`, `validate`, `validateWith` |
| `Table` | `rowCount`, `columnCount`, `get`, `fieldSlice`, `fieldSpan`, `fieldEquals`, `appendField`, `getI64`, `getF64`, `getByName`, `input`, `serialize` |
| header | `hasHeader`, `headerCount`, `header`, `headerSlice`, `headerSpan`, `findColumn` (a hash lookup), `requireColumn` |
| `Reader`, `ChunkReader` | `reader`, `chunkReader`, `next`, `feed`, `finish` |
| `Record` | `record`, `len`, `get`, `fieldSlice`, `fieldSpan`, `fieldEquals`, `getI64`, `getF64`, `bytes`, `clear` |
| write | `serialize`, `serializeWith`, `serializeWithHeader`, `serializedSize`, `recordSize`, `appendRecord`, `writeRecord` |

## Limits

- An input, or with `ChunkReader` a piece and one record, is shorter than 2 GiB − 64 KiB
  (`InputTooLarge`).
- `parseWith` copies the input so that the table can keep it; `parseOwned` does not.
- The API above the engine allocates. A program that passes its `@limits(heap = ..)` ends with a trap;
  only the engine is `@noabort`.
- Python's `csv` and Rust's `csv` accept a quoted field that the end of the input leaves open. Here it
  is always an error: it is how a truncated file looks.

## How it works

`src/core/block.clvr` turns 64 bytes into masks of quotes, delimiters and line ends. A prefix xor of the
quotes gives the bytes between quotes; word arithmetic gives the ends of fields, the starts of records,
the fields with doubled quotes and the bytes that strict CSV refuses. `index.clvr` writes the ends as
offsets and checks the widths. ASCII blocks need no UTF-8 check; the rest go through a lookup-table
validator. A record with anything unusual in it (an error, a stray quote that `lenient` allows, a limit)
is read again by `plain.clvr`, one byte at a time, which finds the exact error. The writer copies runs of
records that would come out as they went in, and otherwise looks at 16 bytes at once.

The parallel index looks at every chunk under both guesses, inside or outside quotes at its start, and
picks the right one when the chunks before it are known.

## Checked

`tests/run.sh` runs all of it in half a minute; `--full` uses ten times the inputs.

- **Laws** (`src/laws.clvr`): 18 proven by the Clever kernel for all inputs, among them `prefix_xor`,
  `masks_step`, `masks_carry`, `masks_bad`, `masks_ends`, `held_step` and `doubled_step` (the masks
  against the grammar), `entry_roundtrip` and `block_inside` (offsets), `short_room` and `other_room`
  (what the writer may write). 4 more are tested on random inputs, not proven: `blocks_are_bytes`,
  `write_quoted`, `decode_written` and `names_found`. The laws speak about words. That the vector code
  makes the right masks, the UTF-8 validator, the parallel index and the loops that join blocks are
  tested, not proven.
- **No aborts**: `clever c --require-noabort`, no trap site, no trap call (`tests/noabort.sh`).
- **7,150 unit checks**.
- **An independent model** in Python (`tests/driver/model.py`): parse, validate, both readers, the
  zero-copy accessors, the parallel parser and the writers on generated and mutated inputs, with the
  `ChunkReader` cut at random places.
- **Python's `csv` and Rust's `csv`** on the same inputs. The two classes of difference are the open quote
  above and, in strict mode, quotes inside unquoted fields.
- **The C ABI** against an oracle in C, in buffers of exactly their size (`tests/c/fuzz.c`): the library
  that direct LLVM makes, and the C of the same engine, made for the test only, under ASan and UBSan; **both Wasm modules** against one in JavaScript (`tests/wasm/run.mjs`).
- **The bindings** (`tests/bindings.sh`), and that the header in git is what the sources give.

Contributed by Shriraj Pawar ([@shrirajpawar4](https://github.com/shrirajpawar4/clever-csv)); see
[NOTICE](NOTICE). The license is **Apache-2.0 WITH LLVM-exception**, as for the repository.
