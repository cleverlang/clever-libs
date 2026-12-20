# Compiler issues met while writing clever-pdf

Compiler: `/Users/betterclever/projects/clever/cleverlang/.lake/build/bin/clever` (the build on
this host, December 2026). Each entry: what happened, a minimal repro, the workaround used.

## 1. This build has the flat package layout only

The build rejects `public import self.x` and module subpaths (`import crypto.hash.{sha256}`),
and wants `clever.toml` in `src/` (`package pdf needs clever.toml in src`). Newer packages
(clever-gzip 0.2.0, tls13) use the src/ module layout.

    // src/api.clvr
    package pdf
    public import self.lex      // error: unknown import form

Workaround: every file is `package pdf` in one flat `src/`, `src/clever.toml` names the package;
lib/crypto's SHA-256/SHA-512 are vendored flat (vendor/crypto) and imported as
`import crypto.{sha256CompressHw, sha512CompressHw}`.

## 2. Vendored package store hash mismatch

Using tls13's `vendor/` store (`CLEVER_CACHE`) for `crypto` failed: the stored snapshot's hash
did not match the one this build computes, and the snapshot uses the newer layout (issue 1).
Workaround: a path dependency on a plain copy (VENDORED.md).

## 3. `return b"..."` does not parse

    fun f(x: U64): Bytes {
      if (x == 0u64) { return b"zero" }   // parse error at b"
      b"other"
    }

Workaround: an if/else expression chain ending in the literal (src/pdferr.clvr errText).

## 4. Heap constants are not implemented

    const KEYS: Bytes = b"/Type/Kids"     // not implemented yet: heap constants

Workaround: the literal is written at each use (src/load.clvr dictGetMany calls).

## 5. `Map<U64, U64>` brings ~1000 trap sites into a `@noabort` export

One `Map<U64, U64>` (font de-duplication) made `clever checks` list about a thousand runtime
trap sites (hash table growth and probing), so the export could not be `@noabort`.
Workaround: a dense `Buf<U64>` index by object id (src/info.clvr fontsJson).

## 6. Bounds facts on local `var` buffers

An index into a local `var b = Bytes()` guarded right before the access
(`if (i < b.len) { b[i] }`) still left a bounds trap site; the same access through a parameter
(`fun getB(b: &Buf<U64>, i: U64): U64 = if (i < b.len) { b[i] } else { 0u64 }`) has none.
Workaround: small parameter helpers (getB, putB, bg, bset, og, oset, lastByte) everywhere.

## 7. Subtraction after non-adjacent guards

`if (ee < s + 9u64) { return }` ... `ee - s` keeps an overflow site; `s > ee || ee - s < 9u64`
next to the use does not. Where the operands are bounded by construction the code uses
`-%`/`+%`/`*%` (wrapping) and says why in a comment.

## 8. No `continue`; reserved identifiers `is`, `data`

Loop bodies are written as if/else; variables renamed.

## 9. Default heap limit 64 MiB without `@limits`

Not a bug, but a surprise for a parser: a 6 KB hostile file whose xref claimed object
4,000,000 grew the dense object table past 64 MiB and trapped (`out of memory`, found by the
fuzzer). Fixed in the package: object numbers are capped at the file's length + 4096, and
src/api.clvr states `@limits(heap = 3584 MiB)` for real documents.
