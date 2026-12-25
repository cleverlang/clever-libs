# clever-csv

CSV parsing and serialization written in CleverLang: configurable delimiters, strict and
lenient modes, errors with byte offsets, optional limits for untrusted input. No
dependencies, no `unsafe`, no `extern`, no capabilities.

Preview. CleverLang only: there is no C ABI.

It is not built like the official format libraries: it allocates, returns owned values and
can trap when the program's heap limit is reached. It is not `@noabort(strict)` and has no
`export fun`, so it is called from CleverLang only, not from C, Rust, Python or JavaScript.

Version 0.1.1. Before the first release, as of 2026-12-25, we found no CSV package
in the CleverLang registry or in the `cleverlang` organization
([research notes](https://github.com/cleverlang/clever-libs/blob/main/formats/csv/docs/research.md)).

## Install

Requires CleverLang 0.4.2. The published package is `@shrirajpawar4/csv`. In a directory with a `clever.toml`:

```sh
clever-pkg add @shrirajpawar4/csv    # pins the version's hash and `caps = []` in clever.toml
clever lock --accept                 # records the dependency's trust surface in clever.lock
clever build --release
```

The package is imported as `csv`. To use a clone of clever-libs instead, depend on the package's path:

```toml
[deps]
csv = { path = "../clever-libs/formats/csv", caps = [] }
```

`caps = []` states that the package is handed no file system, network, clock or randomness;
the compiler enforces it.

## Quick start

```clever
package quickstart

import csv.*

@limits(heap = 256 MiB)

fun main(io: Io): U8 {
  val (out, _, _, _, _, _, _, _) = io
  val result = parse(b"name,quote\r\nAda,\"said \"\"hi\"\"\"\r\n")
  when (result) {
    is Ok -> {
      val field = result.value.get(1u64, 1u64)
      when (field) {
        is Ok -> {
          out.println(field.value)
          if (field.value == b"said \"hi\"") { 0u8 } else { 1u8 }
        }
        is Err -> 1u8
      }
    }
    is Err -> 1u8
  }
}
```

A build has a heap limit of 64 MiB unless the program says otherwise. The program sets it,
not the library, with `@limits(heap = ..)` after the imports of its entry file. Reaching the
limit ends the process with a trap; it is not an error value.

### Header names

With `hasHeader`, the first record is the header. Row numbers of a `Table` then start at the
record after it. Duplicate header names are an error.

```clever
package headers

import csv.*

fun main(io: Io): U8 {
  val config = parseConfig().copy(hasHeader = true)
  val result = parseWith(b"name,born\nAda,1815\nGrace,1906\n", config)
  when (result) {
    is Err -> 1u8
    is Ok -> {
      val born = result.value.getByName(1u64, b"born")
      when (born) {
        is Err -> 1u8
        is Ok -> if (born.value == b"1906" && result.value.rowCount() == 2u64 &&
                     result.value.findColumn(b"name") == Some(0u64)) { 0u8 } else { 1u8 }
      }
    }
  }
}
```

### One record at a time

`Reader` does not build a table, so its memory use beyond the input is bounded by the
largest record. The input itself must still be in memory, and every call of `next` must be
given the same input. With `hasHeader`, the first record it delivers is the header.

```clever
package streaming

import csv.*

fun main(io: Io): U8 {
  val input = b"a,1\nb,2\nc,3\n"
  val made = reader(parseConfig())
  when (made) {
    is Err -> 1u8
    is Ok -> {
      var r = made.value
      var rec = record()
      var count = 0u64
      var more = true
      while (more) decreases (input.len + 1u64 -% count) {
        val got = r.next(input, rec)
        when (got) {
          is Err -> return 1u8
          is Ok -> more = got.value
        }
        if (more) {
          if (rec.len() != 2u64) { return 1u8 }
          count = count + 1u64
        }
      }
      if (count == 3u64) { 0u8 } else { 1u8 }
    }
  }
}
```

### Writing

Every record ends with the line ending, CR LF by default. A field is quoted when `quoteAll`
is set; when it holds the delimiter, a quote, CR or LF; when it is the only field of its
record and is empty; or when it begins with the bytes of a BOM. A call that fails writes
nothing.

```clever
package serializing

import csv.*

fun row(a: &Bytes, b: &Bytes): Buf<Bytes> {
  var r = Buf<Bytes>()
  r.push(a.toBuf())
  r.push(b.toBuf())
  r
}

fun main(io: Io): U8 {
  var rows = Buf<Buf<Bytes>>()
  rows.push(row(b"id", b"note"))
  rows.push(row(b"1", b"a, \"b\""))
  val text = serialize(rows)
  when (text) {
    is Err -> 1u8
    is Ok -> if (text.value == b"id,note\r\n1,\"a, \"\"b\"\"\"\r\n") { 0u8 } else { 1u8 }
  }
}
```

`writeRecord` never grows the buffer. When the record does not fit, the error is
`BufferTooSmall`, its `offset` field holds the number of bytes needed, and the buffer is
unchanged. It does allocate a temporary buffer of the record's size.

```clever
package fixedbuffer

import csv.*

fun add(rec: &mut Buf<Bytes>, field: &Bytes) {
  rec.push(field.toBuf())
}

fun main(io: Io): U8 {
  var rec = Buf<Bytes>()
  add(rec, b"abc")
  add(rec, b"def")
  var small = Bytes.zeros(4u64)
  val failed = writeRecord(small, 0u64, rec, writeConfig())
  when (failed) {
    is Ok -> 1u8
    is Err -> {
      if (failed.error.kind != ErrorKind.BufferTooSmall || failed.error.offset != 9u64) {
        return 1u8
      }
      var enough = Bytes.zeros(failed.error.offset)
      val wrote = writeRecord(enough, 0u64, rec, writeConfig())
      when (wrote) {
        is Err -> 1u8
        is Ok -> if (wrote.value == 9u64 && enough == b"abc,def\r\n") { 0u8 } else { 1u8 }
      }
    }
  }
}
```

`serialize`, `serializeWith`, `serializeWithHeader` and `Table.serialize` require every
record to have the same number of fields and otherwise return `InconsistentWidth`. To write
records of different widths, such as a table parsed with `flexible`, call `appendRecord`
for each.

## Functions

Inputs are byte slices; row and column numbers start at 0. A failure is a `CsvError` value
(see Errors below); a call that fails returns no partial result.

Reading:

- `parse(input)`: a `Table` of all records with the default options; fails on a malformed quote or on records of different widths.
- `parseWith(input, config)`: the same with your options.
- `validate(input, config)`: the number of records, the header included, after the same checks; stores no contents except header names.
- `parseConfig()`: the default `ParseConfig`.
- `reader(config)`: a `Reader`; fails when the delimiter is not valid.
- `Reader.next(input, record)`: puts the next record into `record`; false at the end. After an error every later call returns the same error.
- `record()`: an empty `Record`.
- `Record.len()`: the number of fields.
- `Record.get(col)`: a copy of a field; `ColumnOutOfRange` when there is none.
- `Record.clear()`: removes the fields, keeping the storage.

The parsed table (row numbers do not count the header):

- `Table.rowCount()`: the number of rows.
- `Table.columnCount(row)`: the number of fields of a row; `RowOutOfRange`.
- `Table.get(row, col)`: an owned copy of a field; `RowOutOfRange` or `ColumnOutOfRange`.
- `Table.fieldEquals(row, col, b)`: whether the field is exactly `b`, without a copy.
- `Table.appendField(out, row, col)`: appends the field to a `Buf<U8>` and returns its length.
- `Table.hasHeader()`: whether a header was read.
- `Table.headerCount()`: the number of header names, 0 without a header.
- `Table.header(col)`: a copy of a header name; `ColumnOutOfRange`.
- `Table.findColumn(name)`: the column with that header name, or null.
- `Table.requireColumn(name)`: the same, failing with `MissingHeader` or `MissingColumn`.
- `Table.getByName(row, name)`: the field of a row in that column.
- `Table.serialize(config)`: the table as bytes, the header first if there is one; `InconsistentWidth` when rows differ in width.

Writing (`rows` is a `Buf<Buf<Bytes>>`, `rec` a `Buf<Bytes>`):

- `writeConfig()`: the default `WriteConfig`.
- `serialize(rows)`: bytes, with `writeConfig()`; all rows must have the same width.
- `serializeWith(rows, config)`: the same with your options.
- `serializeWithHeader(header, rows, config)`: the header, then the rows.
- `serializedSize(rows, config)`: the number of bytes, without writing.
- `recordSize(rec, config)`: the size of one record with its line ending.
- `appendRecord(out, rec, config)`: appends one record to a `Buf<U8>` and returns its length; on an error `out` is unchanged.
- `writeRecord(out, at, rec, config)`: writes into a fixed `Bytes` from offset `at` and returns the new offset; `BufferTooSmall` with the needed size, nothing written.

Types: `Table`, `Record`, `Reader`, `ParseConfig`, `WriteConfig`,
`CsvError(kind, offset, row, column)` with `message()`, and the enums `ErrorKind`,
`LineEnding` and `FormulaPolicy`.

## Laws

The package is partly verified. "Proven" holds for every input of the law's types; "tested"
means run on generated inputs, not proven. The trusted base and what no law states are in
[docs/verification.md](https://github.com/cleverlang/clever-libs/blob/main/formats/csv/docs/verification.md).

### Proven by Lean

- `quoted_roundtrip`: a field written between quotes is read back by the parser's transition function, which leaves exactly the rest of the input.
- `plain_roundtrip`: the same for a field that needs no quotes.

Both speak about a list model of a field, not about the byte buffers of the parser and writer.

### Proven by the Clever kernel

- `step_valid`: a step from a valid state gives a valid state.
- `strict_never_lenient`: strict mode refuses a stray quote and a byte after a closing quote.
- `quoting_covers_structure`: a byte the writer does not quote for is read as contents.
- `quoted_stays`: inside quotes a byte leaves the parser inside quotes or just after one.
- `no_silent_drop`: a byte that is not a quote, ends nothing and raises no error is part of the field.
- `quote_never_delimits`: a quote never ends a field, and a valid delimiter is ASCII.
- `plain_run_is_step`: the bytes copied as one run of an unquoted field are those the transition function keeps in it.
- `quoted_run_is_step`: the same inside quotes.
- `stops_is_special`: the parser's run search and the writer's quoting rule name the same bytes.
- `addSize_overflow`: the writer's size sum answers null exactly when it would wrap.
- `addSize_value`: otherwise it answers the sum.

Also proven, as postconditions: the writer's size loop equals its recursive definition
(`bodySize`), and a loop of `step` over a buffer equals its own (`scanStates`, a loop apart
from the parser's).

### Tested, not proven

- `parse_is_spec`: the parser agrees with a byte-at-a-time version, on random bytes.
- `parse_is_spec_csv`: the same on inputs built from CSV's own characters.
- `find_stop_agrees`: the search for a delimiter, quote, CR or LF, 64 bytes at a time, agrees with a byte loop.
- `find_quote_agrees`: the same for the search for a quote.
- `utf8_offset_agrees`: a UTF-8 error offset is found exactly when the bytes are not UTF-8.
- `rows_roundtrip`: written rows parse back to the same rows and are written again as the same bytes.
- `record_size_matches`: `recordSize` equals what `appendRecord` appends.
- `write_matches_append`: `writeRecord` puts what `appendRecord` appends, or leaves the buffer.
- `validate_agrees`: `validate` gives the record count or error of `parseWith`.
- `reader_agrees`: `Reader` delivers the records and error of `parseWith`.
- `Eq.symmetric<Str>`, `Eq.transitive<Str>`: equality of the list type the laws use.

## Errors

Failures are values of type `CsvError(kind, offset, row, column)`. `offset` is a 0-based
byte offset into the input, a BOM included; `row` and `column` are 0-based, and the header
is row 0 while parsing. `message()` returns a fixed text for the kind.

Each entry below says what `offset`, `row` and `column` hold for that `ErrorKind`; they are 0 where not listed.

- `InvalidDelimiter`: none.
- `UnterminatedQuote`: the opening quote; row and column of the field.
- `UnexpectedQuote`: the quote; row, column.
- `InvalidAfterQuote`: the byte after the closing quote; row, column.
- `InconsistentWidth`: parsing: start of the record; row; first missing or extra column. Writing: offset 0.
- `DuplicateHeader`: the second field of that name; its column.
- `MissingHeader`, `MissingColumn`: none.
- `RowOutOfRange`: the row asked for (not counting the header), and the column or 0.
- `ColumnOutOfRange`: the row and column asked for (row 0 for a header or a `Record`).
- `InvalidUtf8`: the first byte that starts no valid sequence.
- `FieldTooLong`: the first byte over the limit; row, column.
- `TooManyColumns`: the delimiter that starts the field over the limit (the record's start when the limit is 0); row, column.
- `TooManyRecords`: start of the record over the limit; row.
- `EmptyRecord`: writing: row.
- `BufferTooSmall`: `offset` is the number of bytes needed.
- `SizeOverflow`, `FormulaRejected`: writing: row, column (for `SizeOverflow` the column may be 0).

While writing, `row` counts records of the output, so a header is row 0.

```clever
package errors

import csv.*

fun main(io: Io): U8 {
  val (out, _, _, _, _, _, _, _) = io
  val result = parse(b"a,b\nc,\"d")
  when (result) {
    is Ok -> 1u8
    is Err -> {
      val e = result.error
      out.println(e.message())
      if (e.kind == ErrorKind.UnterminatedQuote && e.offset == 6u64 && e.row == 1u64 &&
          e.column == 1u64) { 0u8 } else { 1u8 }
    }
  }
}
```

After a `Reader` returns an error, every later call returns the same error.

## Configuration

Start from `parseConfig()` or `writeConfig()` and change fields with `copy`.

`ParseConfig` fields, with their defaults:

- `delimiter` (default `44`, comma): any ASCII byte except quote, CR and LF.
- `lenient` (default `false`): accept stray quotes and bytes after a closing quote.
- `hasHeader` (default `false`): the first record is a header.
- `flexible` (default `false`): records may have different numbers of fields.
- `skipBlankLines` (default `false`): skip empty lines.
- `skipBom` (default `true`): skip a leading BOM.
- `requireUtf8` (default `false`): refuse input that is not UTF-8.
- `maxFieldBytes` (default no limit): longest decoded field.
- `maxColumns` (default no limit): most fields in a record.
- `maxRecords` (default no limit): most records, the header included.

`WriteConfig` fields, with their defaults:

- `delimiter` (default `44`, comma): any ASCII byte except quote, CR and LF.
- `lineEnding` (default `LineEnding.CrLf`): or `LineEnding.Lf`.
- `quoteAll` (default `false`): quote every field.
- `formulas` (default `FormulaPolicy.Keep`): `Keep`, `Reject` or `Prefix`; see Security below.

The quote character is always `"`.

```clever
package configured

import csv.*

fun main(io: Io): U8 {
  val read = parseConfig().copy(
    delimiter = 59u8,
    skipBlankLines = true,
    requireUtf8 = true,
    maxFieldBytes = 1024u64,
    maxColumns = 100u64,
    maxRecords = 10_000u64
  )
  val result = parseWith(b"a;b\n\nc;d\n", read)
  when (result) {
    is Err -> 1u8
    is Ok -> {
      val write = writeConfig().copy(delimiter = 9u8, lineEnding = LineEnding.Lf)
      val text = result.value.serialize(write)
      when (text) {
        is Err -> 1u8
        is Ok -> if (text.value == b"a\tb\nc\td\n") { 0u8 } else { 1u8 }
      }
    }
  }
}
```

## Behavior

- Line ends: outside quotes CR, LF and CR LF each end a record; they may be mixed.
- Final line end: optional; it does not start another record.
- Empty input, or a BOM only: zero records (and, with `hasHeader`, no header).
- Blank line: one record with one empty field; with `skipBlankLines` it is skipped. A line holding `""` is not blank.
- `a,`: two fields, the second empty.
- Quote inside an unquoted field: strict: `UnexpectedQuote`. Lenient: an ordinary byte.
- Byte after a closing quote: strict: `InvalidAfterQuote`. Lenient: kept, and the rest of the field is read as unquoted, so `"a"b` is `ab`.
- End of input inside quotes: `UnterminatedQuote` in both modes; the offset is that of the opening quote.
- Spaces: data; never trimmed.
- BOM: a leading EF BB BF is skipped unless `skipBom` is false.
- NUL and other bytes: data.

Fields are bytes. UTF-8 is not required unless `requireUtf8` is set.

## Security

Parsing untrusted input is memory-safe by the language's checks, but the default
configuration has no limits: set `maxFieldBytes`, `maxColumns` and `maxRecords`, bound the
size of the input before reading it, and choose the program's heap limit.

A spreadsheet may run a field that starts with `=`, `+`, `-`, `@`, TAB or CR as a formula.
The writer keeps such fields as they are by default. Set
`formulas = FormulaPolicy.Reject` or `FormulaPolicy.Prefix` when the output may be opened in
a spreadsheet and the data is not trusted. `Prefix` puts `'` before the field, which changes
the data.

See [docs/security.md](https://github.com/cleverlang/clever-libs/blob/main/formats/csv/docs/security.md). To report a vulnerability see
[SECURITY.md](https://github.com/cleverlang/clever-libs/blob/main/SECURITY.md).

## Limitations

- Called from CleverLang only: there is no `export fun`, and it is not `@noabort(strict)`. It allocates, returns owned values and can trap at the heap limit.
- The whole input must be in memory. There is no chunked or incremental input.
- A `Table` holds a decoded copy of all fields, an 8-byte offset for each field and another for each record, besides your input.
- `Table.serialize` and the `serialize*` functions refuse records of different widths; use `appendRecord`.
- The quote character is fixed, and there is no escape character other than a doubled quote.
- `writeRecord` allocates a temporary buffer.
- The heap limit, 64 MiB by default, is set by the program that uses the library.
- No type conversion, comment lines, trimming or dialect detection.

## Compatibility

- CleverLang 0.4.2 and Lean 4.34.0 (the latter only to check the proofs).
- Accepted by the registry's compiler commit 13b0f86 (checked locally with `tests/registry.sh`).
- Built and tested on macOS arm64 and, in the CI of [its development repository](https://github.com/shrirajpawar4/clever-csv), Linux x86-64. Other targets, including WebAssembly, are untested.
- The format follows RFC 4180, with the extensions listed under Behavior. Line ends written by default are CR LF.

## Benchmarks

Medians of one run on an Apple M4 (CleverLang 0.4.2, built through C), from
[BENCHMARKS.md](https://github.com/cleverlang/clever-libs/blob/main/formats/csv/BENCHMARKS.md), which has the method, the ranges and all
numbers. 20 to 50 MB files.

Each workload gives parse and serialize times as here / Rust `csv` / Python `csv`.

- large (8 short columns, 50 MB): parse 79 / 108 / 514 ms; serialize 105 / 55 / 424 ms.
- wide (10,000 columns): parse 27 / 15 / 116 ms; serialize 35 / 22 / 147 ms.
- long (64 KiB fields): parse 1.6 / 8.4 / 63 ms; serialize 1.1 / 5.3 / 150 ms.
- quoted: parse 21 / 31 / 113 ms; serialize 31 / 20 / 161 ms.
- unicode: parse 29 / 31 / 140 ms (first two tie); serialize 36 / 21 / 114 ms.

- Serialization is 1.6x to 1.9x slower than the Rust crate on every workload but `long`.
- Parsing `wide` is 1.8x slower than the Rust crate, and validating it 1.3x slower.
- On `large` and `unicode`, `validate` and the Rust loop are too close to tell apart.
- A 1 KB file is parsed faster than by the Rust crate, but that mostly measures the cost of setting up its reader.

Behavior differences found by `tests/differential.py` (100,000 seeded inputs; none unexplained):

- Python `csv`: its strict mode keeps a quote inside an unquoted field, which is refused here; its default mode and the Rust crate accept a quoted field that is never closed, refused here.
- Rust `csv`: otherwise agrees on the inputs compared; it has no strict mode.
- PapaParse: returns one more record for a final line end, picks one line end for the whole file, recovers differently from malformed quoting and does not refuse an unclosed quote.

These, and `tests/fuzz.py`, are tests, not proofs.

## Development

See [docs/DEVELOPMENT.md](https://github.com/cleverlang/clever-libs/blob/main/formats/csv/docs/DEVELOPMENT.md). Changes are listed in
[CHANGELOG.md](https://github.com/cleverlang/clever-libs/blob/main/formats/csv/CHANGELOG.md). More programs are in [examples/](https://github.com/cleverlang/clever-libs/tree/main/formats/csv/examples), and the
design is described in [docs/architecture.md](https://github.com/cleverlang/clever-libs/blob/main/formats/csv/docs/architecture.md).

## License

MIT, see [LICENSE](https://github.com/cleverlang/clever-libs/blob/main/formats/csv/LICENSE).
