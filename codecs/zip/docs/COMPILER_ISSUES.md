# Compiler and prelude issues met while building clever-zip

Found with the compiler at `/Users/betterclever/projects/clever/cleverlang/.lake/build/bin/clever`
(2026-12-11). Each has a workaround in the sources; none is fixed here (the compiler repository
is not edited from this lane).

## 1. The prelude's `Bytes.isUtf8()` is not `@noabort`

```clever
fun ok8(b: &Bytes): Bool = b.isUtf8()
@noabort(strict)
export fun f(b: &Bytes, off: U64, n: U64): Bool {
  if (off > b.len || n > b.len - off) { return false }
  ok8(b.sub(off, n))
}
```

`clever c --require-noabort` fails: `strIsUtf8: loop measure did not decrease at 248:3;
overflow at 256:10; ... shift amount out of range at 273:15; precondition failed at 211:26;
strUtf8Run$impl: shift amount out of range at 222:15`. The prelude's validator keeps its
checks, so no `@noabort(strict)` export can validate UTF-8 with it.

Workaround: `utf8Valid` in `src/fields.clvr` (scalar RFC 3629 validator, no trap sites); the
tested law `utf8_ref` (`tests/unit/laws.clvr`, outside src/: a law in src/ pulled the prelude validator and its trap sites into the direct wasm) checks it equals `b.isUtf8()` on generated inputs.

## 2. `proof by bv` neither proves nor refutes a claim with 64-bit divisions by constants

```clever
law dos_from_unix_valid(secs: U64): dosFieldsValid(secs)
  proof by bv
```

(`dosFromUnix`: Hinnant's civil-from-days, divisions by 86400, 146097, 36524, 1460, 365,
153, 5.) `clever prove` reports `failed: bv: not a claim over words the solver refutes`. The
law is tested instead (tests/tested_laws.txt). Not a soundness problem; a missing capability.

## 3. A slice cannot be the receiver of a prelude method

`b.sub(off, n).isUtf8()` is rejected with `slices are borrows: pass it to a function instead
of storing it`, although `.sub(..)` is a slice place and the method only reads. Workaround:
pass the sub-slice to a one-line helper function (as in issue 1).

## 4. (Packaging) clever-gzip's module layout does not load

`clever check src/gzip.clvr` in clever-gzip (master, `src/errors/`, `src/checksum/`, ...
subdirectories, `package gzip`, root `clever.toml`) fails: `` `package gzip` needs a
clever.toml with `name = "gzip"` in src ``. clever-zip uses clever-png's flat layout (all
modules in `src/` with `src/clever.toml`) instead.
