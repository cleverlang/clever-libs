# Compiler issues met while writing clever-brotli

Found with the compiler at /Users/betterclever/projects/clever/cleverlang/.lake/build/bin/clever
(December 2026). Not fixed here (the compiler repository is not edited from this package);
each has a workaround in the sources.

## 1. Strict translation validation rejects a guard the fact engine proves true

An inlined helper whose `if` guard is implied by a dominating length check makes
`CLEVER_TV=strict clever c` fail: one side keeps a branch where the other has an `ite`.

```kotlin
inline fun ld8(ws: &Bytes, at: U64): U64 = if (at < ws.len) { ws[at].toU64() } else { 0u64 }

export fun f(ws: &mut Bytes): U64 {
  if (ws.len < 20000u64) { return 0u64 }
  val bt = ws.loadLe64(0u64) & 255u64
  val m = 1000u64 + (bt << 6)
  var s = 0u64
  for (i in 0u64 until 64u64) {
    s = s +% ld8(ws, m + i)
  }
  s
}
```

```
$ CLEVER_TV=strict clever c a.clvr -o a.c
a.clvr: translation validation: f: the sides differ: ite on (ult.64 (add.64 (add.64 (shl.64 #11 #12) lphi0.11.2) 1000) p1) in [0, 1] against br inl_17_exit
```

With `20000u64` replaced by `5000u64` (the guard no longer provable) it validates.
Workaround: `prepLiterals` (src/commands.clvr) has no early `ws.len < WS_SIZE` return, so its
guards stay; they cost nothing measurable (64 iterations per literal block switch).

## 2. `proof by bv` fails on a law that calls a function with an early `return`

A law over a function whose body is `if (...) { return ... }` followed by a value is
reported as `bv: not a claim over words the solver refutes`, although it holds; the same
function written as one `if`/`else` expression proves.

```kotlin
fun f(n: U64): U64 {
  if (n >= 100u64) { return 0u64 }
  n +% 1u64
}

law f_grows(n: U64): !(n < 50u64) || f(n) >= n
  proof by bv
```

```
$ clever prove a.clvr
FAILED         f_grows  bv: not a claim over words the solver refutes
  show (if !(n < 50u64) then true else (n <= f(n)))
```

With `fun f(n: U64): U64 = if (n >= 100u64) { 0u64 } else { n +% 1u64 }` it is proven.
The law `encode_bound_covers` (src/encode.clvr) proved with an earlier compiler build and
regressed with the December 2026 one. Workaround: `encodeBound` is one expression.
