# Security

## Threat model

The input to the parser and the fields given to the writer may be chosen by an attacker.
The goals considered are: corrupting memory, ending the process, exhausting memory or CPU,
and having written output interpreted differently from what was meant.

Out of scope: the confidentiality of data (nothing here is constant-time, and no `Secret<T>`
is used), the compiler and runtime, and the security of the programs that consume the
fields.

## Memory safety and failure

The sources contain no `unsafe` and no `extern`, and the package declares and needs no
capabilities. Out-of-bounds indexing and integer overflow trap in CleverLang rather than
corrupting memory. A trap ends the process. Malformed input is meant to produce a
`CsvError`; that no input can cause a trap is not proven (no function is marked `@noabort`).
It is tested by the unit tests, the random-input laws and `tests/fuzz.py`.

Every `while` loop has a `decreases` measure, which the compiler requires and checks while
running, so a loop that stopped making progress would trap instead of spinning.

## Resource limits

The defaults are no limits. For untrusted input set them:

| Option | Bounds |
|---|---|
| `maxFieldBytes` | decoded length of one field |
| `maxColumns` | fields in one record |
| `maxRecords` | records, the header included |
| `requireUtf8` | refuses input that is not UTF-8 |

These do not bound the total size of the input, which is read into memory by your program
before the library sees it. Bound it there.

Memory use: `parseWith` holds the decoded contents and an 8-byte offset per field and per
record, so an input made of many tiny fields needs several times its own size. `Reader`
holds one record. `validate` holds at most the header.

## Heap limit

A CleverLang program has a heap limit, 64 MiB unless its entry file says
`@limits(heap = ..)` (after the imports). Only the program can set it, not the library.
Reaching it ends the process with `trap: out of memory`; it is not returned as a `CsvError`
and cannot be caught. Choose the limit together with your input size bound.

## Parser differences

Two programs that read the same CSV differently can be used to hide data from one of them.
The default mode is strict: stray quotes and bytes after a closing quote are errors.
`lenient` accepts them in one particular way, which other software need not share. Bare CR
ends a record here; some parsers treat it as data. A leading BOM is skipped by default.
NUL bytes are data here and may truncate a string elsewhere.

## Formula injection

A spreadsheet may treat a cell that starts with `=`, `+`, `-`, `@`, TAB or CR as a formula,
including a cell read from a quoted CSV field. Quoting does not prevent it.

`WriteConfig.formulas` controls what the writer does with such a field:

- `Keep` (default): written unchanged. The writer preserves data.
- `Reject`: the call fails with `FormulaRejected` and writes nothing.
- `Prefix`: `'` is put before the field. This changes the data, so the field no longer
  round-trips, and numbers such as `-5` are prefixed too.

The check looks at the first byte only. It does not cover a formula behind a leading space
or line feed, full-width forms of these characters, or a spreadsheet that splits the file on
a different delimiter than the one used to write it. It is a mitigation, not a guarantee
about any spreadsheet program.

## Reporting

See [SECURITY.md](../../../SECURITY.md).
