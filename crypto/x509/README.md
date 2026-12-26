# clever-x509

A strict ASN.1 DER parser and an RFC 5280 / WebPKI certificate path verifier in
[Clever](../cleverlang), compiled to one C file with a plain C ABI (`clever c`) and to
WebAssembly (`clever wasm --direct`, Clever's verified emitter, and the LLVM route).
The contract is [docs/DESIGN.md](docs/DESIGN.md).

- **Total.** All exports are `@noabort(strict)`: on every build the compiler proves that no
  input makes them trap (bounds, overflow, shift, division, unwrap), allocate, recurse
  or call the host. No `unsafe`. No trap site in `src/` (`tools/sites.py`), no trap
  instruction in the emitted C, no trap check reachable from an export in either wasm
  module (`tools/wasm_traps.py`). Strict translation validation (`CLEVER_TV=strict`).
- **No allocation.** The caller owns all memory: the certificates, a 64 KiB work table
  for the parsed records, a small output buffer. Each certificate is parsed once; a
  signature is verified at most once per (child, issuer) pair per call.
- **Strict.** DER only in its canonical form (minimal lengths, INTEGERs, OIDs, BIT
  STRINGs, BOOLEANs, Times; no indefinite lengths, high tags or trailing data at any
  level), the full X.509 v3 structure, and the RFC 5280 / CA/Browser Forum rules a client
  can check (DESIGN.md §5.6).
- **Proven laws.** 40 laws checked by the Clever kernel (`proof by bv`: SAT with an LRAT
  certificate checked in the kernel; no `sorry`, no Lean escape hatch, no axioms), each
  about a function the code calls (DESIGN.md §7): DER length canonicality (the decoder
  accepts exactly the encoder's octets), elements fit their parents, low tags, INTEGER
  minimality and value, OID arc minimality, UTF-8 well-formedness, the calendar's
  contiguity behind the validity window, case folding, the wildcard's one-label skip,
  the name-constraint label boundary, CIDR masks, the path-length counter, the error
  ranking.
- **Tested against the world.** x509-limbo (9,768 scored cases, BetterTLS included):
  9,749 agree, every other one listed with its reason (`tests/limbo/expect.txt`).
  Wycheproof: 5,843 signature cases, none wrong. Random signatures from OpenSSL's
  libcrypto (RSA 2048-8192, ECDSA P-256/P-384, Ed25519): none wrong. The same answers
  under ASan/UBSan and, case for case, in both wasm modules.
- **Differentially fuzzed.** 200,000 random WebPKI-shaped chains (13,700 of them valid),
  mutated as DER trees and re-signed by the right issuer, through clever-x509, OpenSSL
  4.1.0, rustls-webpki and Go `crypto/x509`: no path is accepted by clever-x509 alone
  (the gate fails on one), every other disagreement traced to a rule of DESIGN.md §5.6.
  3,000,000 byte-level mutations of real chains: none accepted, none crashing. All of it
  clean under ASan/UBSan.
- **Post-quantum ready.** ML-DSA-44/65/87 keys and signatures are recognised and checked
  (sizes, keyUsage per RFC 9881); with `X509_F_DEFER_PQ` their verification is handed to
  the caller, and with OpenSSL's ML-DSA completing it all six RFC 9881 cases of x509-limbo
  come out right.

## What it verifies

| | |
|---|---|
| signatures | Ed25519; ECDSA P-256 and P-384 with SHA-256/384/512; RSA PKCS#1 v1.5 and PSS (salt = hash length, MGF1 with the same hash) with SHA-256/384/512, 2048..8192-bit moduli; ML-DSA-44/65/87 deferred to the caller (`X509_F_DEFER_PQ`) |
| path building | webpki's depth-first search: anchors before intermediates, an unordered pool of up to 63 intermediates, at most 6 in a path, loop detection, budgets (100 signatures, 200,000 steps, 250,000 name-constraint comparisons), webpki's error ranking |
| per certificate | validity, basicConstraints and pathLen (RFC 5280 counting: self-issued intermediates do not count), keyUsage keyCertSign on CAs, extKeyUsage chaining, unknown critical extensions, key identifiers |
| names | DNS (mozilla::pkix rules, wildcard as a whole leftmost label over at least two labels), IPv4/IPv6; name constraints for dNSName, iPAddress, directoryName (others refused when constrained) |
| not supported | revocation (CRL/OCSP), certificate policies, P-521, SHA-1, DSA, commonName host matching, the Public Suffix List |

## Use from C

Include [`include/clever_x509.h`](include/clever_x509.h) and link the library that
`python3 tools/ffi/ship.py crypto/x509` (from the repository root) builds straight from LLVM IR. Set
`CLEVER_CACHE=$PWD/crypto/x509/vendor` first: the pinned `crypto` dependency is in that store.

```c
#include "clever_x509.h"

static uint64_t work[8192];                 /* x509_work_len(): 64 KiB, the caller's */
uint8_t pending[512];
/* chain: the end entity's DER, then any intermediates' DER, concatenated;
 * anchors: the trusted roots' DER, concatenated */
uint64_t r = x509_verify(chain, chain_len, anchors, anchors_len,
                         (const uint8_t *)"example.com", 11, (uint64_t)time(NULL),
                         0 /* serverAuth */, pending, sizeof pending, work);
if (r == 0) { /* a valid path to one of the anchors, for example.com */ }
```

Results are 0 or an error code (`src/cert.clvr`, `src/chain.clvr`: `E_EXPIRED` 20,
`E_UNKNOWN_ISSUER` 28, `E_BAD_SIG` 29, `E_NAME_MISMATCH` 31, `E_NAME_CONSTRAINTS` 32, ...).
With flag 4 (`X509_F_DEFER_PQ`), a path whose only unverified signatures are ML-DSA ends in
64 (`E_PENDING_PQ`) and `pending` lists them (DESIGN.md §6.4): the caller verifies each
(e.g. with OpenSSL's ML-DSA, as `tests/c/diff.c` does) and accepts only if all hold.

`x509_parse(cert, len, info, 256, work)` parses one certificate and writes its record
(offsets of the TBS, names, key, signature, SAN, ...; DESIGN.md §4) into `info`.

WebAssembly: `out/dist/clever_x509.wasm` (Clever's `--direct` emitter) or
`out/dist/clever_x509.llvm.wasm`; a `&Bytes` is an (i32 pointer, i64 length) pair into the
module's memory, U64 is i64 (`tests/wasm/replay.mjs`). Neither imports anything.

## Tests

`tests/run.sh` is the gate (`--full` for 200,000 fuzz cases); it needs clang, node,
python3, go, cargo (offline), wasm2wat and OpenSSL 4.1.0 (Homebrew `openssl@4`), and the
suites (`tests/suites/fetch.sh`, pinned commits). Heavy steps take the host lock
(`tools/heavy.sh`).

## Benchmarks

See [BENCHMARKS.md](BENCHMARKS.md).

## Layout

```
src/            the package (der, cert, names, chain, sig, rsa, p256, p384, ed25519, hash, api)
include/        the C header (tools/dist.sh; it builds C and both wasm modules into out/dist/)
docs/DESIGN.md  the contract
tests/          the gate, x509-limbo, Wycheproof, libcrypto, the fuzzer, the differential
bench/          the benchmark (C, Rust shim for webpki, wasm)
vendor/store    cleverlang's lib/crypto at 96856c7e, by hash
```
