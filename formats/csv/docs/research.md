# Research notes

Findings that the design rests on, as of 2026-12-25. Toolchain behavior marked "run" was
checked by executing it on macOS arm64 (Apple M4) with CleverLang 0.4.2; the rest comes
from the documentation and may change.

## Sources

| Source | Used for |
|---|---|
| <https://github.com/cleverlang/cleverlang> (`3193573`, 2026-12-24): book, `docs/LLM.md`, spec, prelude, std | language, proofs, tools |
| <https://cleverlang.org/>, <https://cleverlang.org/security/> | install, capabilities |
| <https://pkg.cleverlang.org/>, <https://pkg.cleverlang.org/docs> | registry, publishing |
| `clever-kdf` (`0df661e`), `clever-libs` (`f1f7d01`), `clever-pkg` (`36b5167`), `clever-json` (`77c6750`) | package layout, CI and publishing practice |
| `awesome-cleverlang` (`ea98b8c`), `cleverlang-skill` (`e551668`) | existing packages and guidance |
| RFC 4180, <https://www.rfc-editor.org/rfc/rfc4180> | the format |
| Python `csv`, the Rust `csv` crate, PapaParse | behavior to compare with |

## Existing CSV packages

No CSV package was found in the registry (searches for `csv` and `delimiter`), in the
`cleverlang` organization, or in its pull requests and issues. The nearest code found is
`clevertools/cores/data.clvr` by gauthamzz, a CSV core internal to an application and not a
package. Private or unlisted work cannot be ruled out.

Two official pages say the same about what is missing (read 2026-12-25):

- The standard library tour lists what the library does not have: "No regular expressions,
  compression, HTTP, CSV or TOML." (<https://cleverlang.org/blog/standard-library>)
- The registry's `cleversum`, a CSV column summer, says that it has "no AWK expression
  evaluator or quoted CSV parser". (<https://pkg.cleverlang.org/pkg/cleversum>)

## Toolchain

- 0.4.2 was the newest release with binaries (0.4.3 had a tag and no assets). The project
  pins `0.4.2` and Lean `leanprover/lean4:v4.34.0`.
- A package is a `clever.toml` with `[package] name`, sources in `src/`, all in one
  namespace. A program is a package with a `[[bin]]`; dependencies may be paths (run).
- Without LLVM's `opt`, executables are built through C (run).
- Visibility: `internal` (package), `private` (file).
- `Result` is matched with `is Ok` / `is Err`; `is Ok(t)` patterns are a syntax error (run).
- Borrows cannot be stored or returned.
- `while` needs a `decreases` measure unless the function is `partial` (run).
- `+`, `-`, `*` trap on overflow; `+%` wraps.
- The default heap limit of a build is 64 MiB, set with `@limits(heap = ..)` after the
  imports of the program's entry file; reaching it traps (run).
- `clever prove` exits 4 when a law is unproven (run).
- Releases ship `clever`; `clever-pkg` is a separate download.

## RFC 4180 and this library

RFC 4180 specifies CR LF line ends, an optional final line end, an optional header line,
quoting of fields that contain the delimiter, quotes or line breaks, and a quote written as
two quotes. It says that spaces are part of a field and that all records should have the
same number of fields. This library follows that and additionally accepts bare CR or LF as
line ends, other delimiters, and bytes outside ASCII.

## Registry

- The registry compiles each published version and computes its capabilities and `unsafe`
  and `extern` counts itself; listings also show a law count. Packages are shown as
  "edge-verified", and search has `pure` and `safe` filters. The pages read do not define
  named classification levels or their criteria, so this project claims none.
- `clever-pkg publish --dry-run` works without logging in and packs `README.md`,
  `LICENSE`, `clever.toml`, `clever-pkg.toml` and `src/`, the in-source tests included
  (run). `docs/` and `examples/` are not packed, so relative links in the README do not
  resolve inside the package.
- Published limits: 2 MiB compressed, 16 MiB unpacked, 512 files, no links.
- Dependencies of a published package must be registry packages pinned by hash. This
  package has none.
- Versions are immutable; they can be yanked.
- Unscoped names are reserved for registry administrators, so the name is
  `@shrirajpawar4/csv`.
- Trusted publishing uses the GitHub Actions OIDC token (`id-token: write`) after
  `clever-pkg trust add`. Whether a first version can be published that way is not stated.

## Proof techniques that worked

- Field round trip: a `proof by lean:` induction over a list model, with the transition
  function restated as equations closed by `rfl`.
- Loop equals recursive definition: kernel, with an `ensures` and a loop invariant. The
  per-byte cost had to be written with `select`, not `if`.
- One-step facts: `proof by bv`.
- Did not work: kernel `induction` with `simp` for the round trip; invariants that mention
  the length of a buffer after `push`.
