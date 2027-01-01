# Design

## Shape

HMAC-SHA-256 (RFC 2104), HKDF-SHA-256 (RFC 5869) and PBKDF2-HMAC-SHA-256 (RFC 8018 §5.2) over
`Secret<..>` data, with no dependency and no `unsafe`. The caller owns every buffer. An HKDF or
PBKDF2 output is as long as the slice passed for it; an HMAC tag and an HKDF PRK are 32 bytes.

| File | What |
|---|---|
| `src/kdf.clvr` | the root: `public import self.hash.*` |
| `src/api.clvr` | the six exports, each calling one function of `hash/` |
| `src/abi.h` | appended to the C header: the 32-byte buffers and `CLEVER_KDF_SHA256_LEN` |
| `src/hash/sha2.clvr` | SHA-256 over secret data; FIPS 180-4 as printed, for the laws |
| `src/hash/hmac.clvr` | `HmacKey`, HMAC, the verify, the block helpers HKDF and PBKDF2 share |
| `src/hash/hkdf.clvr` | Extract, Expand (also from a prepared key) |
| `src/hash/pbkdf2.clvr` | PBKDF2 (also from a prepared key) |

The layout is lib/crypto's `hash/` group, with the exports in `api.clvr`. SHA-256 and
`HmacKey`, `hmacKey`, `hmacWith`, `hmac`, `hkdfExtract`, `hkdfExpand`, `hkdfExpandWith` are
clever-tls13's, names and signatures kept (NOTICE; each file header lists what changed).

## API

| Export | Result |
|---|---|
| `hmac_sha256(out, key, msg)` | out = HMAC-SHA-256(key, msg) |
| `hmac_sha256_verify(key, msg, tag)` | tag == HMAC-SHA-256(key, msg), in constant time |
| `hkdf_sha256_extract(prk, salt, ikm)` | prk = HKDF-Extract(salt, ikm) |
| `hkdf_sha256_expand(out, prk, info)` | out = HKDF-Expand(prk, info, out.len) |
| `hkdf_sha256(out, salt, ikm, info)` | Extract, then Expand |
| `pbkdf2_sha256(out, password, salt, iterations)` | out = PBKDF2(.., out.len) |

All six return `Bool` and are `@noabort(strict)`. Only an entry file's exports are exports, so
they are in `src/api.clvr`, the entry file of `ffi.toml`, and the functions behind them stay in
`hash/`. `tools/dist.sh` builds one unit, `clever_kdf` (`.c`, `.h`, `.wasm`): about 370 KB of C
and 29 KB of Wasm, the 64 rounds unrolled. In the header (checked in as `include/clever_kdf.h`)
each slice is a pointer and a `uint64_t` length; pointers must be valid for their lengths and an
output overlaps no input. `out` of `hmac_sha256`, `tag` of `hmac_sha256_verify` and `prk` of
`hkdf_sha256_extract` are arrays: in C a pointer to exactly 32 bytes, with no length.
`ffi.toml`'s `header_append` adds `src/abi.h` to the header, which says so and defines
`CLEVER_KDF_SHA256_LEN`.

In CleverLang (`import kdf.*`): `hmac`, `hmacVerify`, `hkdfExtract`, `hkdfExpand`, `pbkdf2`,
`sha256Secret` (not exported: lib/crypto exports `sha256`) and tls's SHA-256 steps. `hmacKey`
absorbs a key's two pads once; use does not change the `HmacKey`, so `hmacWith`,
`hkdfExpandWith` and `pbkdf2With` reuse it. Public bytes (`Bytes`, `Array<U8, N>`, `b".."`)
pass where `&Slice<Secret<U8>>` is asked for.

## Refusals

A refusal returns `false` and is decided from the lengths and the count before anything is
written, so the output is untouched; on `true` every byte of the output is written. The checks
are the predicates the laws speak about (`hmacLenOk`, `hkdfLenOk`, `pbkdf2LenOk`). The limits
follow from SHA-256's, fewer than 2^64 bits (FIPS 180-4 §5.1.1):

| Limit | Value | Why |
|---|---|---|
| key, salt of HMAC and Extract, prk, password | 2^61 - 1 | the 64-bit length field |
| msg, ikm | 2^61 - 65 | the inner hash absorbs the 64-byte K ^ ipad first |
| HKDF info | 2^61 - 98 | T(i-1) and the counter go into the same HMAC |
| HKDF out.len | 8160 | 255 * 32: the counter is one octet (RFC 5869 §2.3) |
| PBKDF2 salt | 2^61 - 69 | U_1's message is S \|\| INT(i) |
| PBKDF2 out.len | 1 to 137438953440 | (2^32 - 1) * 32 (RFC 8018 §5.2 step 1) |
| PBKDF2 iterations | at least 1 | "a positive integer" |

`hmac`, `hmacWith`, `hkdfExtract` and the SHA-256 functions keep tls's unchecked `Unit` form:
past the limits their lengths wrap and the result is not HMAC or SHA-256, but nothing traps.

Where the RFCs leave a choice, the choices follow Go's standard library, the JDK, RustCrypto,
ring, OpenSSL 3 and BoringSSL:

- **Accepted, not refused**: empty keys, salts, IKM, info, messages and passwords, as all six
  accept them (but for the JDK's empty PBKDF2 salt). An empty HKDF salt acts as 32 zero bytes.
- **HKDF accepts out.len = 0, PBKDF2 refuses it.** RFC 5869 allows L = 0: `true`, nothing
  written, as in Go, RustCrypto, ring and BoringSSL. RFC 8018 calls dkLen a positive integer;
  Go and the JDK refuse 0.
- **A PRK shorter than 32 bytes is accepted**, though RFC 5869 §2.3 asks for at least HashLen
  octets: Go, OpenSSL, BoringSSL (outside FIPS mode) and tls accept it, the JDK and RustCrypto
  refuse. `hkdfExpandWith` has no PRK length, so a refusal would bind only one of the two forms.
- **0 iterations are refused, with no floor or cap**: the JDK, ring (by type), OpenSSL and
  BoringSSL refuse 0, Go and RustCrypto run it as 1, and none caps the count outside FIPS mode.
  The cost is the caller's policy (SCRAM, RFC 5802 §9, bounds the count it accepts).
- **A refusal leaves the output untouched**, which none of the six promises: BoringSSL's PBKDF2
  writes its output and then fails on 0 iterations.

## Cost

In calls of the compression function, for a key of k bytes, a message of n, a salt of s, an
output of L and a count c. `sha256Finish` compresses ⌊n / 64⌋ whole blocks and
`sha256PadBlocks(n % 64)` of padding, ⌊(n + 72) / 64⌋ in all (`sha256PadBlocks_total`).

| Operation | Compressions | Example |
|---|---|---|
| `sha256Secret` | ⌊(n + 72) / 64⌋ | n = 32: 1 |
| `hmacKey` | 2, plus ⌊(k + 72) / 64⌋ if k > 64 | k = 20: 2 |
| `hmacWith` | ⌊(n + 136) / 64⌋ | n = 32: 2 |
| `hmac`, `hmac_sha256`, the verify | `hmacKey` + `hmacWith` | k = 20, n = 32: 4 |
| `hkdfExpandWith` | ⌈L / 32⌉ `hmacWith`: info + 1 bytes, then info + 33 | L 42, info 10: 4 |
| `pbkdf2With`, ⌈dkLen / 32⌉ blocks | per block ⌊(s + 140) / 64⌋ + 2 * (c - 1) | see below |

`hkdfExpand` and `pbkdf2` add `hmacKey` of the PRK or password. Each U_j after U_1 starts from
the prepared key and costs 2, so 600000 iterations for 32 bytes with a 16-byte salt cost 1200000.

## Secrets

Keys, passwords, IKM, PRKs, `HmacKey`, SHA-256 states, the T(i) and U_j and every output are
`Secret<..>`: the compiler refuses a branch, an index or a trap that depends on one (`clever
secrets`, every file). Messages, salts and info are typed secret too, so that one HMAC serves
(U_j and T(i) are HMAC messages). A received tag, the lengths and the count are public. A key
longer than 64 bytes is hashed first, so its length shows in the time.

The one `declassify` (`tests/declassify.expect`) is in `tagEq32`, behind the verify: the 1-bit
verdict `diff != 0`, after the XORs of all 32 bytes are OR-ed into one word. The verdict is what
a verify returns, and where the tags differ does not change the time. All six libraries above
offer such a comparison (`hmac.Equal`, `MessageDigest.isEqual`, `Mac::verify_slice`,
`hmac::verify`, `CRYPTO_memcmp`).

This is a property of the source, checked by the compiler; clang keeping it and the CPU's
instructions taking data-independent time are assumed.

The stack is erased by the compiler, not by this source: the generated code zeroes the stack a
secret computation used when control leaves it (`clever secrets` reports it). For a C host that
is each call of an export: on x86-64 and AArch64 everything the call used, elsewhere a fixed 4
to 64 KiB below the caller's frame. A CleverLang caller that holds a secret is part of the
computation: its stack, with what these functions left on it, is erased when its outermost
function that handles secret data returns to one that handles none, and not at each call.
Speculation, registers, frames below the erased region and caller-owned memory (an `HmacKey`
the caller keeps) are not covered.

## What is proven

40 laws, at the end of each file under `src/hash/`. **20 are proven by Clever's kernel**
(`proof by bv`: 12 in sha2, 3 in hmac, 3 in hkdf, 2 in pbkdf2) **and 5 by Lean**:

- **SHA-256's pieces**: Ch, Maj, Σ0, Σ1, σ0, σ1, the schedule step, T1 and T2 are FIPS 180-4's
  as printed; the padding fits in the fewest blocks; a message of n bytes takes ⌊(n + 72) / 64⌋
  compressions; the length field is the exact bit length.
- **HMAC**: for every accepted message the inner length field is exact; output blocks cover an
  output exactly, the last one cut.
- **HKDF**: an accepted length needs at most 255 blocks; the counter is 1, 2, .. and never
  wraps; T(i-1) || info || i is within HMAC's limit.
- **PBKDF2**: the 32-bit block index is 1, 2, .. and never wraps; S || INT(i) is within HMAC's
  limit.
- **By Lean** (`proof by lean:` against the model `clever lean` emits; core Lean 4.34.0, no
  `sorry`, only the axioms `propext`, `Classical.choice`, `Quot.sound`): `round32_spec` (one
  round), `compress_spec` (the compression function is FIPS 180-4's), `sha256Finish_buf` (the
  padding and finish of every message held in a 256-byte buffer are FIPS 180-4's; its proof
  contains the claim for every message within SHA-256's limit), `sha256Secret_buf` (the hash
  of every message of up to 256 bytes is `specSha256`'s) and `sha256Finish3_buf` (the finish
  of three adjacent slices of a 256-byte buffer is the finish of their concatenation; its
  proof contains the claim for three messages of up to 2^60 bytes in all). Checking the Lean
  proofs of `sha2.clvr` takes about 200 s and under 2.5 GB.

The other 15 are tested, not proven (`tests/tested_laws.txt`, with reasons; `clever test`
samples at least 20 inputs each, at least 300 with `--full`). Nine say that a function equals a
specification written from its standard (`specFinish`, `specSha256`, `specHmac`, `specExtract`,
`specExpand`, `specPbkdf2`) or, for the three-slice forms, itself on the concatenation. Two
reasons recur. In CleverLang's Lean model a `Bytes` value has no size bound while `.len`
wraps at 2^64, so a law over a `Bytes` parameter cannot be proven as stated. And the model of a
file carries none of the laws of the files it uses, so the HMAC, HKDF and PBKDF2 laws would
have to restate SHA-256's proofs. `pbkdf2_spec` and `pbkdf2_prefix` sample counts from 1 to 64,
so that one sample fits the interpreter's step budget. Four more pin the specifications to
fixed values (FIPS 180-4's examples, RFC 4231, RFC 5869, two PBKDF2 records of
`tests/vectors`); two check that a shorter output is a prefix of a longer one. The gate fails
when a law is neither proven nor on the list, or when the list names a law that is proven or
gone. It runs `clever laws --vacuity` on every file under `src/hash/`, which reports the length
guards of the tested laws as never true, since sampled inputs are far below the limits.

`@noabort(strict)` is proven for all six exports on every build (`tests/noabort.expect`), and
the C and Wasm of `tools/dist.sh` are built with `--require-noabort` under `CLEVER_TV=strict`. The block writes in
`hkdfExpandWith` and `pbkdf2With` sit under a guard that is always true (`outTake_covers`),
written out for the checker.

**Not proven**: that the specification functions are the RFCs (they are short, written to be
read against them, and pinned by vectors), that HMAC, HKDF or PBKDF2 are secure, constant time
beyond what `clever secrets` checks, or anything about the C and Wasm on a machine. clang and
the CPU are trusted.

## Tests

`tests/run.sh` (its head lists the steps). Expected values come from the RFCs, from Python and
OpenSSL 4.1.0 agreeing byte for byte (`tests/vectors/README.md`), and from the OpenSSL command
line; never from the code.

- `tests/kat/` runs the 65 records of `tests/vectors/*_sha256.tv` through the exports and the
  CleverLang functions: 945 checks, 34 of them of its own parser, hex, decimal and base64. They
  cover keys around 64 bytes, padding at 55 to 57, 63 to 65 and 119/120 bytes, the HKDF counter
  and last block, PBKDF2 block indices above 255 and counts up to 600000, prepared keys used
  twice, and SCRAM-SHA-256 (RFC 7677). Outputs start as 0xA5, so a byte not written, or written
  past the length, shows.
- `tests/refusals/` (288 checks): the refusals a real buffer reaches (HKDF at 8161, PBKDF2 at 0
  bytes and 0 iterations, every byte of a wrong tag) leave the buffer untouched; HKDF at 8160
  and 0 and short PRKs are accepted, and two runs on 0xA5 and 0x5A write the same bytes.
- `tests/refusals/limits.c` (98 cases) calls the C exports with every pointer into an unreadable
  page: past each limit the export must return `false` without a fault, at the limit it must
  fault.
- 20 random cases per function (200 with `--full`) from `openssl mac` and `openssl kdf`, HKDF
  info up to 1199 bytes, read by `tests/kat/`. `include/clever_kdf.h` must regenerate byte for byte.

## Limits

SHA-256 only: no SHA-512 variants. The verify takes the full 32-byte tag, not a truncated one.
No streaming HMAC (init, update, final). No SCRAM, SASLprep or channel binding: the SCRAM test
computes RFC 7677's example only. No fuzzing, no C tests against reference libraries, no
benchmarks. Not audited.
