# clever-kdf

HMAC-SHA-256 (RFC 2104), HKDF-SHA-256 (RFC 5869) and PBKDF2-HMAC-SHA-256 (RFC 8018) in pure
CleverLang 0.5.0 or later (0 C implementation files, 0 `unsafe` in `src/`, no dependencies).

You own every buffer. An HKDF or PBKDF2 output is as long as the slice you pass for it; an HMAC
tag and an HKDF PRK are 32 bytes. Keys, passwords, prepared HMAC keys and derived keys are
`Secret<..>`: the compiler refuses any branch, memory index or trap that depends on them. The
six C exports are `@noabort(strict)` and return `false`, leaving their output untouched, when a
length or the iteration count is out of range. `include/clever_kdf.h` is the C header; the C and
Wasm are generated from `src/api.clvr` by `tools/dist.sh` into `out/dist/` and are not checked in.
The package is also published at [github.com/puneet2019/clever-kdf](https://github.com/puneet2019/clever-kdf).

Version 0.1.0 is new code. Its tests and proofs are described below; nobody outside the project has
audited it yet. Read [docs/DESIGN.md](docs/DESIGN.md) before you trust it with real secrets.

## Derive a key

Create a `demo/` directory in this package (`crypto/kdf`) with these two files.

`demo/clever.toml`

```toml
[package]
name = "demo"

[deps]
kdf = { path = ".." }

[[bin]]
name = "demo"
entry = "main.clvr"
```

`demo/main.clvr`

```clever
package demo

import kdf.*

fun main(io: Io): U8 {
  // PBKDF2-HMAC-SHA-256("password", "salt", 4096 iterations, 32 bytes)
  var dk: Array<Secret<U8>, 32> = [0; 32]
  if (!pbkdf2(dk, b"password", b"salt", 4096u32)) { return 1u8 }
  // HKDF: a 42-byte key for one context, from dk
  var prk: Array<Secret<U8>, 32> = [0; 32]
  hkdfExtract(prk, b"salt", dk)
  var okm: Array<Secret<U8>, 42> = [0; 42]
  if (!hkdfExpand(okm, prk, b"context")) { return 2u8 }
  0u8
}
```

Build and run it from `demo/`. Success exits silently with status `0`.

```sh
CLEVER_ENGINE=lean clever build --no-lock -o build
build/demo
```

With a dependency outside the working directory (here `..`), CleverLang 0.5.0 needs
`CLEVER_ENGINE=lean`: its native engine does not find one. The tests ran with that engine.

For several derivations from one secret, make its HMAC key once with `hmacKey` and pass it to
`hmacWith`, `hkdfExpandWith` or `pbkdf2With`. `hmacVerify` and `hmac_sha256_verify` compare a
tag in constant time. HKDF accepts an empty output and PBKDF2 refuses one; the limits and the
reasons are in [docs/DESIGN.md](docs/DESIGN.md).

From C, run `tools/dist.sh` to write `clever_kdf.c` (one translation unit with all six
functions) and `clever_kdf.wasm` to `out/dist/`, link the C and include
`include/clever_kdf.h`. A slice is a pointer and a `uint64_t` length. Three buffers have no length and are
exactly 32 bytes (`CLEVER_KDF_SHA256_LEN`): `out` of `hmac_sha256`, `tag` of
`hmac_sha256_verify` and `prk` of `hkdf_sha256_extract`.

## Architecture and verified invariants

**25 laws proven: 20 bit-vector proofs by Clever's kernel and 5 Lean proofs.** 15 more are
tested, not proven (`tests/tested_laws.txt`). The proofs concern SHA-256 and the length and
counter arithmetic, not the security of HMAC, HKDF or PBKDF2. SHA-256's proofs compare its
code with FIPS 180-4 as printed.

| Module | Proofs | Invariants |
|---|---:|---|
| [SHA-256](src/hash/sha2.clvr) | 12 BV + 5 Lean | Helpers; compression; the hash of ≤ 256 bytes. |
| [HMAC](src/hash/hmac.clvr) | 3 BV | Exact inner length field; output blocks cover the output. |
| [HKDF](src/hash/hkdf.clvr) | 3 BV | At most 255 blocks; no counter wrap; messages within limits. |
| [PBKDF2](src/hash/pbkdf2.clvr) | 2 BV | No block index wrap; messages within HMAC's limit. |

That HMAC, HKDF and PBKDF2 equal specifications written from their RFCs is tested, against
published vectors and OpenSSL. [docs/DESIGN.md](docs/DESIGN.md) says what is proven, tested and
assumed.

## Build and verify

Set `CLEVER_BIN` to the compiler or put `clever` on PATH. The gate also needs a C compiler
and OpenSSL 3 or newer on PATH (`openssl mac`, `openssl kdf`).

```sh
tests/run.sh
tests/run.sh --full
```

The gate checks the sources and their formatting, proves every law (or tests it, if
`tests/tested_laws.txt` lists it) and checks each law's guard for vacuity, compares the
exports' @noabort obligations and the `declassify` sites with `tests/noabort.expect` and
`tests/declassify.expect`, runs the CleverLang vector and refusal tests and the C limit test,
compares random cases with OpenSSL, and checks that `include/` is current. `--full` samples more.

## License

[Apache License 2.0 with LLVM Exceptions](LICENSE) (`Apache-2.0 WITH LLVM-exception`). See also [NOTICE](NOTICE).
