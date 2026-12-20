# Compiler issues met while writing clever-passwd

Compiler: `/Users/betterclever/projects/clever/cleverlang/.lake/build/bin/clever` (cleverlang
main, December 2026). Each entry: a minimal repro, what happens, and the workaround used here.

## 1. `clever wasm --direct` has no floating point

```clever
package t
@noabort(strict)
export fun ff(a: U64, b: U64): U64 {
  val x = a.toF64() * 1.5f64 + b.toF64()
  x.toBits()
}
```

`clever wasm t.clvr --direct` fails: `Wasm direct: function ff: primitive f64.fromu64 is not
supported by the direct wasm emitter (use clever wasm)`; `F64.fromBits` fails the same way
(`primitive f64.fromBits`). The C and LLVM-wasm routes accept it.

**Workaround.** zxcvbn's estimates are IEEE doubles. src/sf.clvr implements the operations the
estimator needs (`+ * /`, from-integer, `Math.round`, truncation, log10) on non-negative doubles
in integer arithmetic, rounding to nearest even; tests/c/sfcheck.c checks them bit for bit
against the hardware on millions of operands. It costs little (a few hundred soft operations
per password) and makes every target (C, LLVM wasm, direct wasm) compute the same bits.

## 2. Float-to-integer conversions are never discharged

```clever
@noabort(strict)
export fun f(x: U64): U64 {
  val g = x.toF64() * 3.0f64
  if (g < 1.0e18f64 && g >= 0.0f64) { g.truncU64() } else { 0u64 }
}
```

`--require-noabort` keeps the `overflow` trap site of `truncU64` although the guard excludes
every out-of-range value and NaN: the fact engine has no facts about floats. Moot here after
issue 1 (sf.clvr's `sfTrunc` works on the bits), but any `@noabort` float code meets it.

## 3. Loop counters and bounded index arithmetic keep overflow sites

```clever
fun count(b: &Bytes): U64 {
  var c = 0u64
  for (i in 0u64 until b.len) { if (b[i] == 0u8) { c = c + 1u64 } }
  c
}
```

`c + 1u64` keeps an `overflow` site (c <= i < b.len is not inferred), as do `i + 1u64` with
`i < n` from an enclosing loop bound or guard on another variable, `j - i` after `i <= j`
established in a caller, etc. **Workaround:** index and counter arithmetic whose range is
bounded by construction (<= 256 units, <= 16384 matches) uses the wrapping operators, with the
bounds stated next to the declarations (src/ws.clvr) and the guarded accessors refusing any
offset outside the buffer; the differential tests check the results.

## 4. Line numbers in `--require-noabort` reports are package-global

The reported `line:col` of a trap site counts lines across the package's files concatenated in
name order (two lines between files), not within the file. tools/sites.py maps them back.

## 5. `proof by decide` on the soft-float laws: an internal panic or no answer

```clever
fun fromU64Ok(): Bool {
  var ok = true
  for (n in 0u64 until 64u64) { if (sfTrunc(sfFromU64(n)) != n) { ok = false } }
  ok
}
law from_u64_exact(): fromU64Ok()
  proof by decide
```

(src/sf.clvr's `sfFromU64` / `sfTrunc`.) `clever prove src/sf.clvr` runs for about four minutes
and then prints `INTERNAL PANIC: Nat.shiftl exponent is too big` (the kernel evaluation of a
U64 shift by a computed amount appears to build the shifted natural number before masking).
The laws over `sfMul` / `sfDiv` (`fact_table`, `nck_pascal`, `brute_above_floor`) did not
finish in 15 minutes. `proof by bv` does not apply (loops, constant-array indexing).

**Workaround.** These six closed laws (no free variables) have no `proof` clause: tests/run.sh
evaluates each with `clever test` (one evaluation decides a closed claim) and lists them in
tests/tested_laws.txt, and tests/c/sfcheck.c compares the soft-float routines bit for bit with
the hardware's IEEE operations on millions of operands.
