# Changelog

## 0.1.1 (2026-12-25)

README and package description only; the library is unchanged.

- The README's tables are bullet lists, its in-page links are plain words and each bullet is
  on one line, so the registry page shows it correctly.

## 0.1.0 (2026-12-25)

First version.

- Parsing into a `Table` (`parse`, `parseWith`), validation without storing contents
  (`validate`) and record-by-record reading of an in-memory input (`Reader`).
- Options: delimiter, strict or lenient, header row, uneven widths, blank lines, BOM, UTF-8
  check, limits on field length, columns and records.
- Writing: whole inputs, single records, and into a fixed buffer; CR LF or LF; quote all;
  formula policy.
- Errors with kind, byte offset, row and column.
- The UTF-8 check is written as `Buf.isUtf8()`: the compiler the registry runs on uploads
  does not have `strIsUtf8`. `tests/registry.sh` checks the sources with that compiler.
- `tests/mutate.sh` runs mutation testing over the laws; tests were added for the cases it
  showed nothing to pin down (error positions, the largest size, quoting with `'` as
  delimiter, `validate` storing nothing).
- Runs of ordinary bytes are searched 64 bytes at a time, and `Table.serialize` decides
  once per field whether to quote it.
- The entry file is `src/csv.clvr`; every public declaration has a doc comment; the
  internal tests are in `tests/`.
- Field-level round-trip laws proven by Lean; further laws proven by the Clever kernel;
  whole-parser and whole-record laws tested.
