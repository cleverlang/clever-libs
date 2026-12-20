# Official NIST ACVP Test Vectors (FIPS 203 & FIPS 204)

Extracted from the official NIST [`usnistgov/ACVP-Server`](https://github.com/usnistgov/ACVP-Server) repository (`gen-val/json-files/`).

- **ACVP-Server commit**: `975de31eb83d87039ec88934fdc47d8c312b892d` (committed `2026-08-12T19:29:36Z`)
- **Base URL**: `https://raw.githubusercontent.com/usnistgov/ACVP-Server/975de31eb83d87039ec88934fdc47d8c312b892d/gen-val/json-files/`
- **Source datasets**:
  - `ML-KEM-keyGen-FIPS203/{prompt.json,expectedResults.json}` (`vsId=42`, `revision=FIPS203`)
  - `ML-KEM-encapDecap-FIPS203/{prompt.json,expectedResults.json}` (`vsId=42`, `revision=FIPS203`)
  - `ML-DSA-keyGen-FIPS204/{prompt.json,expectedResults.json}` (`vsId=42`, `revision=FIPS204`)
  - `ML-DSA-sigGen-FIPS204/{prompt.json,expectedResults.json}` (`vsId=42`, `revision=FIPS204`)
  - `ML-DSA-sigVer-FIPS204/{prompt.json,expectedResults.json}` (`vsId=42`, `revision=FIPS204`)

All non-preHash ACVP test cases for ML-KEM-768, ML-KEM-1024, ML-DSA-44, ML-DSA-65, and ML-DSA-87 are included without truncation (640 vectors total, ~9.11 MiB).

## File Inventory

| File | Parameter Set | Vectors | Breakdown | Size |
| :--- | :--- | ---: | :--- | ---: |
| `mlkem768_keygen.vec` | ML-KEM-768 | 25 | 25 AFT keyGen | 179 KiB |
| `mlkem768_encapdecap.vec` | ML-KEM-768 | 55 | 25 encap, 10 decap, 10 ekCheck (5 pass / 5 fail), 10 dkCheck (5 pass / 5 fail) | 256 KiB |
| `mlkem1024_keygen.vec` | ML-KEM-1024 | 25 | 25 AFT keyGen | 235 KiB |
| `mlkem1024_encapdecap.vec` | ML-KEM-1024 | 55 | 25 encap, 10 decap, 10 ekCheck (5 pass / 5 fail), 10 dkCheck (5 pass / 5 fail) | 345 KiB |
| `mldsa44_keygen.vec` | ML-DSA-44 | 25 | 25 AFT keyGen | 192 KiB |
| `mldsa44_siggen.vec` | ML-DSA-44 | 90 | 15 each: external-pure / internal-msg / internal-extMu × (det / hedged) | 1.3 MiB |
| `mldsa44_sigver.vec` | ML-DSA-44 | 45 | 15 each: external-pure / internal-msg / internal-extMu (9 pass / 36 fail total) | 583 KiB |
| `mldsa65_keygen.vec` | ML-DSA-65 | 25 | 25 AFT keyGen | 295 KiB |
| `mldsa65_siggen.vec` | ML-DSA-65 | 90 | 15 each: external-pure / internal-msg / internal-extMu × (det / hedged) | 1.7 MiB |
| `mldsa65_sigver.vec` | ML-DSA-65 | 45 | 15 each: external-pure / internal-msg / internal-extMu (9 pass / 36 fail total) | 674 KiB |
| `mldsa87_keygen.vec` | ML-DSA-87 | 25 | 25 AFT keyGen | 368 KiB |
| `mldsa87_siggen.vec` | ML-DSA-87 | 90 | 15 each: external-pure / internal-msg / internal-extMu × (det / hedged) | 2.2 MiB |
| `mldsa87_sigver.vec` | ML-DSA-87 | 45 | 15 each: external-pure / internal-msg / internal-extMu (9 pass / 36 fail total) | 904 KiB |
| **Total** | | **640** | **160 ML-KEM + 480 ML-DSA** | **9.11 MiB** |

## `.vec` Line-Oriented Format

All `.vec` files share a single minimal stanza format:
- Lines beginning with `#` are header comments.
- Test cases are separated by one blank line (and terminated by a trailing newline).
- Each line inside a stanza has the form `key=value` with no surrounding whitespace.
- Byte strings are encoded in lowercase hexadecimal. An empty value (`context=`) represents a 0-byte string.
- Booleans are encoded as `1` (true) or `0` (false).
- `tgId` and `tcId` preserve the original NIST ACVP testGroup / testCase IDs verbatim.

### ML-KEM KeyGen (`mlkem*_keygen.vec`)
Keys per stanza: `tgId`, `tcId`, `d` (32 B), `z` (32 B), `ek` (1184 / 1568 B), `dk` (2400 / 3168 B).
Tests `ML-KEM.KeyGen_internal(d, z) -> (ek, dk)` (FIPS 203 Algorithm 16).

### ML-KEM EncapDecap (`mlkem*_encapdecap.vec`)
Common keys: `tgId`, `tcId`, `function`.
- `function=encapsulation`: `ek`, `m` (32 B), `c` (1088 / 1568 B), `k` (32 B) — tests `ML-KEM.Encaps_internal(ek, m) -> (k, c)` (FIPS 203 Algorithm 17).
- `function=decapsulation`: `dk`, `c`, `k` (32 B) — tests `ML-KEM.Decaps_internal(dk, c) -> k` (FIPS 203 Algorithm 18), including implicit rejection cases.
- `function=encapsulationKeyCheck`: `ek`, `testPassed` (`1`/`0`) — tests FIPS 203 §7.2 encapsulation key validation (modulus check `coeff < 3329`).
- `function=decapsulationKeyCheck`: `dk`, `testPassed` (`1`/`0`) — tests FIPS 203 §7.3 decapsulation key validation (`H(ek) == dk[768k+32..768k+64]`).

### ML-DSA KeyGen (`mldsa*_keygen.vec`)
Keys per stanza: `tgId`, `tcId`, `seed` (32 B `ξ`), `pk` (1312 / 1952 / 2592 B), `sk` (2560 / 4032 / 4896 B).
Tests `ML-DSA.KeyGen_internal(ξ) -> (pk, sk)` (FIPS 204 Algorithm 6).

### ML-DSA SigGen (`mldsa*_siggen.vec`)
Keys per stanza: `tgId`, `tcId`, `interface` (`external` | `internal`), `deterministic` (`1` | `0`), `externalMu` (`1` | `0`), `sk`, `rnd` (32 B), [`context`], (`message` | `mu`), `signature` (2420 / 3309 / 4627 B).
- `rnd` is always emitted as 32 bytes: `00..00` when `deterministic=1`, and the prompt's 32-byte `rnd` when `deterministic=0`.
- `interface=external` (`externalMu=0`): pure ML-DSA signing with `context` (0..255 B) and `message`; forms `M' = 0x00 || len(ctx) || ctx || M` then runs `ML-DSA.Sign_internal(sk, M', rnd)`.
- `interface=internal, externalMu=0`: runs `ML-DSA.Sign_internal(sk, message, rnd)` directly on raw `message` (no `0x00 || len(ctx) || ctx` prefix).
- `interface=internal, externalMu=1`: runs `ML-DSA.Sign_internal` with precomputed 64-byte `mu = H(tr || M', 64)` directly.

### ML-DSA SigVer (`mldsa*_sigver.vec`)
Keys per stanza: `tgId`, `tcId`, `interface` (`external` | `internal`), `externalMu` (`1` | `0`), `pk`, [`context`], (`message` | `mu`), `signature`, `testPassed` (`1` | `0`).
- Covers both valid (`testPassed=1`) and invalid (`testPassed=0`) signatures across all three interfaces (`external` pure, `internal` raw message, and `internal` `externalMu`).

## SLH-DSA (FIPS 205)

Generate the 65.6 MiB SLH-DSA corpus locally with
`python3 tools/import_slhdsa_acvp.py <fastslhdsa>/vectors/acvp`.
The importer reads the per-set splits of the NIST internal-projection files
supplied by fastslhdsa. The generated `tests/vectors/slhdsa/` directory is
ignored by Git. The full release gate uses these files for both C and Wasm.
