# Compiler issues met while writing clever-markdown

Worked around in this package; not fixed in the compiler (this repository never edits it).

## 1. Byte-string literals cannot be indexed under `@noabort`

```clever
package t
@noabort(strict)
export fun g(out: &mut Bytes): U64 {
  val s = b"<p>"
  if (out.len > 0u64 && s.len > 0u64) { out[0u64] = s[0u64] }
  0u64
}
```

`clever c u.clvr --require-noabort` reports `noabort g: FAILED (sites g: index out of bounds
at 5:53)`: the access `s[0u64]` is not proven in range even behind `s.len > 0u64` (the length
of a literal is not a fact the engine knows). A renderer writes hundreds of fixed strings, so
the literals live in one generated constant array instead (`tools/gen_lits.py` ->
`src/lits.clvr`: `LIT_DATA`, `LIT_OFF`, `LIT_LEN`, ids `L_*`), copied out by `emitLit` with
guarded reads. Expected: a `b"..."` literal's length should be known, like a const array's.

## 2. No `continue`

`if (i == 3u64) { continue }` in a `for` body is rejected ("unknown name `continue`"). There is no `continue` statement; loops that skip to the next iteration are written with an
`if`/`else` around the rest of the body (e.g. `incorporateLine`).

## 3. Checked `+`/`-`/`*` everywhere means hundreds of overflow sites

Every `+` is checked, and the fact engine proves few of them in a parser whose offsets are
bounded only by the input length. The package uses the wrapping operators (`+%`, `-%`, `*%`)
throughout, with every buffer access going through guarded accessors (`at`, `put`, `rd`,
`wr`: an out-of-range read gives 0 and an out-of-range write is dropped), and inputs limited
to below 2^31 bytes so that no offset sum can wrap. The differential tests (spec, fuzzing,
ASan/UBSan of the C build) check that results are exact. A way to state "this sum is below
2^32 because both operands are offsets into a buffer" once per function would let the
checked forms stay.
