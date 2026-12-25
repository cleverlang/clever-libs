# Development

Commands are run from `formats/csv`.

## Setup

- CleverLang 0.4.2 (`clever-toolchain`) and `clever-pkg`.
- Lean, the version in `lean-toolchain`, installed with elan.
- A C compiler if LLVM's `opt` is not installed.
- Python 3 for the differential and fuzz tests.

## Checks

```sh
tests/run.sh                          # check, format, proofs, tests, examples, harnesses, pack
tests/readme.sh                       # README.md renders, and its clever blocks run
tests/registry.sh                     # the registry's compiler accepts src/
python3 tests/differential.py --seed 1
python3 tests/fuzz.py --seed 1
```

All must pass before a change is merged. `run.sh` includes `differential.py --cases 30000
--seed 1` and 500 rounds of `fuzz.py --seed 1`.

`tests/mutate.sh` (mutation testing of the laws, about two minutes) is run after a change of
the parser or writer; record new survivors in `docs/verification.md`.

The registry compiles uploads with `cleverc`, a different compiler from `clever`, and
`clever-pkg publish --dry-run` does not use it. `tests/registry.sh` builds `cleverc` at the
pinned commit (about a minute; `CLEVERC_CORE=path` reuses a build) and checks `src/` with it.
Without `--offline` it also fails when the registry has moved to another commit; then update
`PIN` in the script and run it again.

Optional: `differential.py --rust` (first `cargo build --release --locked` in
`tests/diff_rust`), `differential.py --papaparse` (first `npm ci` in `tests/diff_papaparse`)
and `fuzz.py --asan`.

## Rules

- No `unsafe`, no `extern`, no capabilities, no dependencies in `src/`.
- Every state change of the parser goes through `step` and `emits`. Do not add a second
  state machine outside `spec.clvr`.
- A law that does not prove is listed in `tests/tested_laws.txt` and described as tested.
  `tests/run.sh` fails when that list and the prover's output differ. Do not weaken a law or
  delete a failing test to get the checks to pass.
- A change of behavior updates the Behavior list in the README, a test, and `CHANGELOG.md`.
- A bug fix comes with a test that fails without it.
- Format with `clever fmt`.
- The registry's Markdown renderer has no tables, in-page links or indented bullet continuations; `tests/readme.sh` rejects them and relative links in the README.

## Changing the transition function

The two Lean proofs in `src/laws.clvr` restate `step`, `emits`, `ends` and `okDelim` as
`have` equations closed by `rfl`. After changing any of these (or `special`), update the
equations to match. `clever lean src/laws.clvr -o Model.lean` shows the Lean model they are
checked against.

A Clever kernel proof that has not finished in well under a minute is unlikely to finish;
reformulate it.
