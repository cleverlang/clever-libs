# lib-auth sprint (`perf/c2-lib-auth`), 23-24 December 2026

Compiler: Clever 0.4.2, clang 23.1.5. Host: Apple M5, heavily shared, so results are CPU cycles of the
benchmark process (`-DBENCH_CYCLES`), 11 alternating rounds, median. Baseline: the `dist/` at `bad5ac5`.

## Before and after (thousands of cycles per operation)

| Workload | Before | After | Change | vs competitor before | after |
| :--- | ---: | ---: | ---: | ---: | ---: |
| JWT HS256 verify | 8.238 | 1.920 | 4.29x | 1.00x `jsonwebtoken` | **4.26x** |
| JWT ES256 verify | 185.721 | 122.266 | 1.52x | 3.63x `jsonwebtoken` | **5.48x** |
| JWT EdDSA verify | 98.304 | 98.545 | 1.00x | 1.13x `jsonwebtoken` | **1.12x** |
| WebAuthn ES256 | 184.808 | 126.187 | 1.46x | 0.89x OpenSSL (signature only) | **1.32x** |
| CBOR validate, 140 B | 0.561 | 0.418 | 1.34x | 2.37x `ciborium-ll` | **3.18x** |
| COSE_Sign1 ES256 | 185.602 | 133.069 | 1.39x | 3.71x `coset` + `p256` | **5.33x** |

EdDSA moves by a few percent between runs, so read its change as none.

Building blocks, instructions per call (`/usr/bin/time -l`): HMAC-SHA256 over 197 B 25506 -> 1453;
Base64url decode to 3 KB 73059 -> 3513; Base64url encode of 3 KB 46402 -> 1939.

## Wins

- `089c8e7` fix(crypto/auth): find cleverlang's heavy.sh in either checkout location
- `4b36562` fix(crypto/auth): pass isNeg as a byte in cbor_map_find_int
- `015dfd5` perf(crypto/auth): HMAC-SHA256 on Secret vector SHA-256 rounds
- `341ab5f` perf(crypto/auth): vector Base64url encode and decode
- `018552a` perf(crypto/auth): one-pass JSON field index, word-at-a-time strings, vector JWS split
- `d7d4921` perf(crypto/auth): P-256 verify with wNAF, Jacobian additions and a static G table
- `81e50be` perf(crypto/auth): short CBOR heads, ASCII runs and inline Ed25519 multiply
- `2e332e9` perf(crypto/auth): keep scalar HMAC rounds on Wasm
- `ea89b1f` bench(crypto/auth): optional CPU-cycle mode for loaded hosts
- `87c8919` perf(crypto/auth): scalar Base64url and JWS split on Wasm too
- `4eb5803` build(crypto/auth): regenerate dist with Clever 0.4.2

## Tried and dropped

- Smaller key tables for short JSON objects: no change in cycles.
- `Fp25519.inv` for the Ed25519 encoding: wrong results as written, and no fewer instructions.

## Open

- **x86-64 is behind on EdDSA** (0.41x-0.48x of `ed25519-dalek`'s vector backend, Zen 5) and only ties on
  HS256: Clever 0.4.2 lowers the SHA-256 intrinsics to instructions on Arm only.
- Clever 0.4.2 stopped inlining `feMul` and slowed CBOR heads compared with the compiler that made the old
  `dist/`. Both are worked around in the sources here.
- Wasm with Clever 0.4.2 is slower than the previous `dist/` on two paths: HS256 in the LLVM module (0.73x)
  and CBOR in the direct module (0.47x). The old sources built with 0.4.2 are no faster on either.
- **Blood's `pkg/jwt` was not measured:** its source and benchmark are here, but no Blood compiler was found
  on this host.
- The checks of `tests/run.sh` were run as separate lanes, not through the script end to end.
