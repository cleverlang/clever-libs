# Architecture

## Layers

```text
machine.clvr   step, emits: the transition function (8 states, one byte at a time)
   |
runs.clvr      where a run of ordinary bytes ends, 64 bytes at a time
   |
scan.clvr      scanRecord, advance: one record from an offset; limits, width, header check
   |
csv.clvr       parse, parseWith, validate        reader.clvr   Reader, Record
table.clvr     Table: decoded contents and offsets
write.clvr     the writer: check and measure, then write
config.clvr, error.clvr     options and errors
laws.clvr, spec.clvr        specifications and laws (no public function)
```

All files are one package, `csv`. Declarations marked `internal` or `private` are not part
of the public API.

## Transition function

States: start of field, unquoted, quoted, after a quote inside a quoted field, field ended,
record ended, and two errors. `step(state, byte, delimiter, lenient)` gives the next state
and `emits(state, byte, delimiter, lenient)` says whether the byte belongs to the field's
contents. It is a pure function of bytes, which is what makes the field laws provable.

The lenient flag is a `U8`, not a `Bool`, because that is the form the proofs went through
with.

## One engine

`parseWith`, `validate` and `Reader.next` all call `advance`, which calls `scanRecord`.
There is one copy of the parsing logic. `scanRecord` takes each state change from `step` and
`emits`. In the unquoted and quoted states it additionally finds the end of a run of bytes
that `step` keeps in the same state and appends the run in one copy. `runs.clvr` does the
search: the first 16 bytes one by one, then 64 bytes at a time with vector comparisons. In
lenient mode a quote does not end an unquoted run. That the bytes searched for are the ones
`step` leaves the state on is proven (`plain_run_is_step`, `quoted_run_is_step`); that the
search finds the first of them is tested (`find_stop_agrees`, `find_quote_agrees` and a test
with a match at every position). CR LF is joined into
one record end by `scanRecord`, not by `step`.

`spec.clvr` holds `parseSpec`, a second parser that does the same byte by byte with `push`.
It exists only so that the law `parse_is_spec` can compare the two. That law is tested, not
proven. `parseSpec` covers the default options with any delimiter, strict or lenient, and
records of any width.

## Data layout

A `Table` owns three buffers: the decoded contents of all fields one after the other, the
end offset of each field, and the end index of each record. `get` copies a field out;
`fieldEquals` and `appendField` do not allocate a copy of their own.

A `Record` is the same layout for one record, and is cleared and reused by `Reader.next`.

The language does not let a borrow be stored or returned, so no type in the API holds a
view into the input. `Reader` stores a position, and the input is passed to every call of
`next`. Passing a different input is memory-safe but gives meaningless results.

`validate` stores no field contents, except the header record when `hasHeader` is set, to
find duplicate names with a `Map`.

## Order of checks

1. The delimiter (`InvalidDelimiter`).
2. UTF-8 over the whole input, if `requireUtf8` (`InvalidUtf8`). It therefore takes
   precedence over any structural error.
3. Then record by record: record and column limits, the field scan (quotes, field length,
   columns), width, duplicate header names.

Limits are checked before the byte that would exceed them is appended.

## Writer

Every public writing function first checks the delimiter, the widths and the formula policy
and computes the exact size with overflow checks. Only then does it write, so a failed call
leaves the output unchanged. `Table.serialize` notes while measuring which fields need
quotes, one bit per field, and does not search them a second time. A field of 64 bytes or
more is searched with `runs.clvr`; shorter ones byte by byte. A field is quoted when `quoteAll` is set, when it holds the
delimiter, a quote, CR or LF, when it is a record's only field and empty (it would otherwise
be a blank line), when it begins with a BOM (the reader would otherwise skip it), and when
the delimiter is `'` and the formula prefix is added.

The writer does not use the transition function. Its agreement with the parser is stated by
`quoted_roundtrip` and `plain_roundtrip` over a list model of the quoting (`esc`) and tested
for the real functions by `rows_roundtrip`.

## Behavior

The list of parsing behavior is in the [README](../README.md#behavior).

A blank line is a record with one empty field, so with the default fixed width it is an
`InconsistentWidth` error in a file with several columns. Use `skipBlankLines` to accept
blank lines.

Writing a parsed table does not reproduce the input bytes: quoting and line ends are those
of the `WriteConfig`, a skipped BOM is not written back, and a blank line that was read as a
record is written as `""`.
