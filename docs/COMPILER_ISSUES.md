# Compiler issues met while building clever-yaml

Compiler: cleverlang `.lake/build/bin/clever`, commit 79f63e4 (2026-12-11). Each entry has a
minimal repro, what happens, and the workaround in this repository.

## 1. `clever wasm --direct` has no integer-to-double conversion (`f64.fromu64`)

```clever
@noabort(strict)
export fun to_bits(v: U64): U64 = v.toF64().toBits()
```

```
$ clever wasm f.clvr --direct -o f.wasm
f.clvr: Wasm direct: function `to_bits`: primitive `f64.fromu64` is not supported by the direct wasm emitter (use clever wasm)
```

(exit status 1, no output file.) The same for `I64.toF64()`. The LLVM route (`clever wasm
--via-c`) and `clever c` are fine.

Workaround: `u53Bits(v)` in src/base.clvr builds the IEEE bits of an integer below 2^53 from
its highest set bit (exact there: every such integer is a double). Law `u53_bits` /
`u53_bits_small` (src/laws.clvr) compare it with `toF64().toBits()`; they are tested, not
proven (`clever test`, tests/tested_laws.txt), because the kernel's bit-vector model has no
integer-to-float conversion to compare against either.

## 2. `clever wasm --direct` has no `F64.fromBits` (nor float comparisons on it)

```clever
@noabort(strict)
export fun is_nan(bits: U64): Bool {
  val f = F64.fromBits(bits)
  !(f == f)
}
```

```
$ clever wasm g.clvr --direct -o g.wasm
g.clvr: Wasm direct: function `is_nan`: primitive `f64.fromBits` is not supported by the direct wasm emitter (use clever wasm)
```

Workaround: NaN and the infinities are recognised from the bits (exponent field 0x7FF) in
`dateMs` (src/keys.clvr); the library does all its number work on integer bits (Eisel-Lemire
and big-integer fallbacks for parsing, Schubfach for printing), so no float primitive is left.

## 3. `CLEVER_TV=strict` and `import std.*`

Known on main (not new here): strict translation validation rejects programs that import the
standard library. clever-yaml imports nothing (`std` included), so its builds run with
`CLEVER_TV=strict` throughout.
