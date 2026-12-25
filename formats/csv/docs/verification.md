# Verification status

Statements here are of four kinds: enforced by the compiler, proven, tested, or assumed.
The law statuses are those of `clever prove` 0.4.2 with Lean 4.34.0, from a passing run of
`tests/run.sh` on macOS arm64. To reproduce them run `tests/run.sh`, or `clever prove` on
one file of `src/`.

## 1. Enforced by the compiler

- Memory safety of safe CleverLang: borrows are second class, and indexing is bounds
  checked.
- Integer `+`, `-`, `*` overflow traps instead of wrapping.
- `while` loops carry a `decreases` measure; a measure that does not decrease traps.
- `when` over `Result` and enums is exhaustive.
- A consumer that declares `caps = []` for this package gets a build error if it uses a
  capability.

A trap is a safe failure, not the absence of failure: it is not proven that no input traps.

The sources contain no `unsafe` and no `extern`; `tests/run.sh` checks this, and
`clever gate` reports 0 `unsafe`, 0 `sorry` and 0 `axiom`.

## 2. Proven

A proven law holds for every input of its types.

### Lean, `proof by lean:` (axioms: propext, Classical.choice, Quot.sound)

| Law | Statement |
|---|---|
| `quoted_roundtrip` | For every field `f`, rest of input `r`, valid delimiter, either mode, and byte `t` that ends a field: reading `"` + `f` with quotes doubled + `"` + `t` + `r` from the start state gives exactly `f` and leaves exactly `r` |
| `plain_roundtrip` | The same for `f` + `t` + `r` when `f` holds no delimiter, quote, CR or LF |

Both are about the transition function (`step`, `emits`) applied by the list functions
`dec` and `rest` to a list of bytes. `esc` is a list model of the writer's quoting. The laws
do not speak about `scanRecord`, about `emitField`, or about the joining of CR and LF.

### Clever kernel

| Law | Statement |
|---|---|
| `step_valid` | from a valid state, `step` gives a valid state |
| `strict_never_lenient` | strict mode refuses a quote in an unquoted field, and an ordinary byte after a closing quote |
| `quoting_covers_structure` | a byte the writer does not quote for is read as contents, at the start of a field and inside it |
| `quoted_stays` | inside quotes, the next state is inside quotes or after a quote |
| `plain_run_is_step`, `quoted_run_is_step` | the bytes at which the run search stops are those on which `step` leaves the unquoted or quoted state |
| `stops_is_special` | the run search and the writer's quoting rule name the same bytes |
| `no_silent_drop` | from the four reading states, a byte other than a quote that does not end the field or raise an error belongs to the contents |
| `quote_never_delimits` | with a valid delimiter a quote never ends a field, and the delimiter is ASCII |
| `addSize_overflow` | `addSize` answers null exactly when the sum wraps |
| `addSize_value` | otherwise it answers the sum |
| `bodySize` (`ensures`, loop invariant) | the writer's size loop equals the recursive definition in which a quote costs 2 and any other byte 1 |
| `scanStates` (`ensures`, loop invariant) | a loop of `step` over a byte buffer equals its recursive definition |

`scanStates` is a separate loop in `spec.clvr`. It shows that such a loop can be verified;
it proves nothing about `scanRecord`, the loop the parser runs.

`bodySize` does not prove that the writer emits that many bytes; that is tested.

### Generated laws

`@derive(Eq)` states laws of equality, which `clever prove` also reports:

| Laws | Status |
|---|---|
| `Eq.lawful`, `Eq.reflexive`, `Eq.symmetric`, `Eq.transitive` for `ErrorKind` and `CsvError` | proven by Lean in the run of `error.clvr` (axioms: propext, and for all but two of them Quot.sound) |
| `Eq.reflexive<Str>` | Clever kernel |
| `Eq.symmetric<Str>`, `Eq.transitive<Str>` | tested only (`Str` is the list type of the laws) |

A run of `clever prove` on another file that uses `ErrorKind` or `CsvError` reports some of
these again as unproven; the proof from `error.clvr` is the one that counts.

## 3. Tested

Not proven. Each law here is run by `clever test` on generated inputs, and listed in
`tests/tested_laws.txt`.

| Law | Statement |
|---|---|
| `parse_is_spec` | the optimized parser gives the same table or error as the byte-at-a-time `parseSpec`, on random bytes (any delimiter, strict or lenient, any width) |
| `parse_is_spec_csv` | the same on inputs built from CSV's own characters, comma delimiter |
| `find_stop_agrees`, `find_quote_agrees` | the run searches agree with a byte loop, on inputs long enough to be searched in blocks |
| `utf8_offset_agrees` | the UTF-8 error offset is the length exactly when the prelude says the bytes are UTF-8 |
| `rows_roundtrip` | rows written by `serializeWith` parse back to the same rows and are written again as the same bytes |
| `record_size_matches` | `recordSize` equals what `appendRecord` appends |
| `write_matches_append` | `writeRecord` puts what `appendRecord` appends, or reports the size and leaves the buffer |
| `validate_agrees` | `validate` gives the record count or error of `parseWith` |
| `reader_agrees` | `Reader` delivers the records and error of `parseWith` |
| `Eq.symmetric<Str>`, `Eq.transitive<Str>` | equality of the list type |

Also tested: the unit tests in `tests/unit` and `tests/machine_test.clvr`, the programs in
`examples/`, the README examples (`tests/readme.sh`), differential comparison
(`tests/differential.py`) and fuzzing (`tests/fuzz.py`).

`clever laws --vacuity` is run on `laws.clvr` and `spec.clvr`, so that a law of this package
whose guard never holds on the samples fails the checks.

## Not proven

- That `scanRecord` and `advance` refine the list model, or `parseSpec`.
- That the byte-buffer writer refines `esc`.
- The round trip of records and tables. The field laws compose informally; nothing checks
  that composition.
- Limits, width checks, header handling, blank lines, BOM and UTF-8 checks.
- Error offsets, rows and columns.
- Absence of traps, including heap exhaustion.
- Anything about performance.

## Mutation testing

Tested, not proven. `tests/mutate.sh` changes one function at a time and asks
`clever spec-mutate` whether some law then fails, with seed 1 and 100 random inputs per law.
The command counts only the laws of the file it is given, so the script first joins the
sources, without tests, into one file. Mutants that no law killed were then applied one by
one to a copy of the package, and the unit tests of `tests/unit` and
`tests/machine_test.clvr` were run on them.

| Function | Mutants | Do not compile | Killed by a law | No law, killed by a test | Equivalent |
|---|---|---|---|---|---|
| `step` | 137 | 0 | 135 | 2 | 0 |
| `emits` | 28 | 0 | 27 | 1 | 0 |
| `scanRecord` | 150 | 9 | 99 | 35 | 7 |
| `advance` | 86 | 12 | 43 | 26 | 5 |
| `checkHeader` | 13 | 4 | 1 | 7 | 1 |
| `utf8ErrorOffset` | 112 | 0 | 27 | 84 | 1 |
| `needsQuotes` | 25 | 2 | 5 | 18 | 0 |
| `hasSpecial` | 14 | 2 | 4 | 4 | 4 |
| `fieldSize` | 34 | 6 | 12 | 8 | 8 |
| `emitField` | 5 | 5 | 0 | 0 | 0 |
| `emitAs` | 33 | 2 | 22 | 5 | 4 |
| `emitUpToQuotes` | 17 | 2 | 2 | 13 | 0 |
| `addSize` | 8 | 1 | 6 | 1 | 0 |
| `checkWidth` | 11 | 1 | 2 | 7 | 1 |
| `stops` | 17 | 0 | 17 | 0 | 0 |
| `plainStop` | 7 | 0 | 4 | 3 | 0 |
| `findStop` | 22 | 2 | 15 | 0 | 5 |
| `findStopBlocks` | 50 | 0 | 31 | 1 | 18 |
| `findQuote` | 58 | 0 | 44 | 0 | 14 |

The laws alone leave much of `utf8ErrorOffset`, `advance`, `checkHeader`, `needsQuotes`,
`checkWidth` and `emitUpToQuotes` unpinned: random inputs are short and seldom reach a
duplicate name, a limit, a particular lead byte or a long field, and nothing states error
positions. Those rest on unit tests. `bodySize` is not in the table: its postcondition is
proven.

"Equivalent" means judged, by reading, to change no result for any caller on any input that
fits in memory: the choice between the fast and the plain path (of the run searches, and of
the writer for long and short fields), comparisons that run only when the two sides differ,
arguments of a symmetric or commutative function, values that are always 0 where they are
used, and the `SizeOverflow` errors, which need a field of about 2^63 bytes. It is a
judgement, not a proof.

Mutation testing showed things that neither a law nor a test pinned down, now tested: the
sum in `addSize` when it is exactly the largest `U64`, the row of `InconsistentWidth` while
parsing and of `FormulaRejected` while writing, the offset of `TooManyColumns` after a BOM,
quoting when `'` is the delimiter, that a scan that does not keep stores nothing, and the
bytes written for fields of 64 bytes or more.

## `clever gate`

`tests/run.sh` runs `clever gate src/spec.clvr --allow prove`. The verdict is
`pass-relaxed`: the `prove` check fails because of the tested laws and is allowed to. The
`axioms`, `unsafe`, `sorry` and `axiom` checks pass. The checks about `@noabort`, C exports
and WebAssembly do not apply.

## The registry's compiler

The registry compiles uploads with the self-hosted compiler `cleverc`. `tests/registry.sh`
checks `src/` with `cleverc` at commit 13b0f86, the one the registry reported on 2026-12-25,
using the standard library and prelude of the local toolchain (the registry has its own
standard library). This shows that the compiler accepts the sources. It proves no law, and
only the registry itself can confirm an upload.

## What `clever trust` tells a consumer

`clever trust src/csv.clvr` reports, for the code a build of that file contains, what the
compiler established and what it did not. The numbers of the run on 2026-12-25 (CleverLang
0.4.2, macOS arm64, built through C):

| Line | Value | Meaning |
|---|---|---|
| proven, removed checks | 1293 | run-time checks (bounds, overflow, measure and others) removed because the compiler showed they cannot fail |
| checked, trap sites | 1387 | checks that remain and end the process if they fail |
| assumed, laws | 1 not proven (not checked) | a law that the report did not establish |

A remaining trap site is not a known failure: it is a check the compiler did not remove. The
report also names what is trusted (the C compiler, the runtime, the C library, the CPU).

## 4. Assumed (trusted base)

- The Lean 4.34.0 kernel.
- The Clever kernel. Its soundness is proven in Lean upstream; running it trusts the
  compiled binary.
- The translation from Clever to what the provers check. Upstream states that part of this
  translation is tested, not proven.
- The compiler front end, the C backend, the C compiler and the runtime. Proofs are about
  the source program, not the machine code.
- The prelude (`Buf`, `Map`, `isUtf8`), the operating system and the hardware.

See the compiler's
[SECURITY.md](https://github.com/cleverlang/cleverlang/blob/main/SECURITY.md) for its own
account of the trusted base.
