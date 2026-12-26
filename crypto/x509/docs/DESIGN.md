# clever-x509: design

A strict ASN.1 DER reader and an RFC 5280 / WebPKI certificate path verifier in Clever,
compiled to one C file (`out/dist/clever_x509.c` + `.h`) and to WebAssembly (Clever's verified
`--direct` emitter and the LLVM route). This document is the contract: the code, the laws,
the tests and the differential harnesses are all checked against what is written here.

## 1. Goals and non-goals

**Goals**

1. *Total.* Every export is `@noabort(strict)`: the compiler proves that no input makes
   it trap (bounds, overflow, shift, division, unwrap), allocate, recurse or call the host.
   No `unsafe`. Zero trap sites in the package (`tools/sites.py`), `CLEVER_TV=strict`.
2. *Strict.* DER is accepted only in its canonical form (§3). A certificate that a lenient
   parser would "repair" is rejected, with a specific error.
3. *Correct path validation.* RFC 5280 §6 as profiled by the CA/Browser Forum and
   implemented by rustls-webpki (the closest reference for *what a TLS client accepts*),
   with the RFC 5280 behaviours webpki omits made explicit (§5.6).
4. *Proven where it matters.* Kernel-checked laws (no `sorry`, no unaudited axioms) for
   the parts whose bugs become bypasses: DER length/tag canonicality, INTEGER/OID
   decoding, the path-length counter, DNS/wildcard/name-constraint matching, and the
   validity-window comparison (§7).
5. *Fast and allocation-free.* No heap anywhere; each certificate is parsed once into a
   fixed-size record on the stack; signatures are verified at most once per (child,
   issuer) pair. Benchmarked honestly against OpenSSL 4.1.0 and rustls-webpki (§9).
6. *Differentially tested.* Against OpenSSL 4.1.0, rustls-webpki 0.103 and Go
   `crypto/x509`, on x509-limbo (which carries the BetterTLS suites), Wycheproof
   signature vectors, and mutated chains, under ASan/UBSan (§8).

**Non-goals (stated, not hidden)**

- Revocation (CRL, OCSP), certificate policies (§6.1.3 (d)-(g) policy tree), and
  policy constraints/inhibitAnyPolicy *processing*: the extensions are recognised (so a
  critical one does not fail as "unknown"), the policy tree is not built. webpki makes the
  same choice.
- P-521, secp256k1, RSA keys below 2048 or above 8192 bits (or not a multiple of 8), SHA-1,
  MD5, DSA.
  A certificate signed with one of these fails with `X509_ERR_UNSUPPORTED_SIG`.
- Subject common-name host matching (deprecated; webpki and Go ignore it too).
- Name canonicalisation (RFC 5280 §7.1 caseIgnoreMatch): issuer/subject chaining and
  directoryName constraints compare DER bytes exactly, as webpki and Go do.
- BER, indefinite lengths, high-tag-number form, lengths of four or more octets
  (a certificate is at most 64 KiB here).

## 2. Package layout

```
src/
  layout.clvr   guarded byte access (rd8/wr8/rd64/bytesEq)
  der.clvr      the DER core: headers, lengths, tags, INTEGER, OID, BOOLEAN, BIT STRING,
               Time; laws on canonicality and decoding soundness
  hash.clvr     SHA-256, SHA-384, SHA-512 over public data (ARMv8 SHA where present)
  ed25519.clvr  Ed25519 verification (RFC 8032), from clever-tls13
  p256.clvr     ECDSA P-256 verification, from clever-tls13 (crypto's Weierstrass curve)
  p384.clvr     ECDSA P-384 verification: p256.clvr at six limbs
  rsa.clvr      RSA: 2048..8192-bit Montgomery exponentiation, PKCS#1 v1.5 and PSS
  sig.clvr      algorithm identifiers -> verification; the ML-DSA hook (§6.4)
  cert.clvr     one certificate -> a fixed record of offsets and decoded fields
  names.clvr    DNS ids, wildcards, IP addresses, name constraints; laws
  chain.clvr    path building and validation; the path-length law
  api.clvr      the C/wasm ABI
```

## 3. DER (der.clvr)

A *header* at offset `p` of a buffer, bounded by `end`, is decoded into one `U64`:
`tag << 56 | header_len << 48 | content_len`, or `DER_BAD`. Accepted iff:

| rule | rejects |
|---|---|
| tag low-number form (`tag & 0x1F != 0x1F`) | high-tag-number form |
| first length octet `< 0x80`: short form | — |
| `0x81 L` with `L >= 0x80` | `81 7F` (non-minimal) |
| `0x82 H L` with value `>= 0x100` | `82 00 80` |
| `0x83 ...` with value `>= 0x10000` | `83 00 01 00` |
| anything else | `0x80` (indefinite), `0x84`+ (too long), `0xFF` |
| `header_len + content_len <= end - p` without wrap-around | truncation, length overflow |

Element readers built on it:

- **INTEGER**: non-empty; minimal two's complement (not `00` followed by a byte `< 0x80`,
  not `FF` followed by a byte `>= 0x80`). Positive-only where the field must be positive
  (serial numbers > 0 are *not* required: RFC 5280 says "MUST be positive" for CAs, but
  zero/negative serials exist in the wild and parse). Serial numbers: at most 20 content
  octets (RFC 5280 §4.1.2.2).
- **BOOLEAN**: one content octet, `00` or `FF` only. DEFAULT values must not be encoded
  (DER §11.5): `critical FALSE` and `cA FALSE` are rejected.
- **OID**: non-empty; every sub-identifier minimal (no leading `0x80` octet); the last
  octet has bit 8 clear.
- **BIT STRING**: at least one octet; unused-bit count 0..7, 0 when empty; the unused bits
  are zero. For a NamedBitList (keyUsage) the last octet must carry a set bit at the
  last used position (no trailing zero bits, X.690 §11.2.2).
- **Time**: UTCTime `YYMMDDHHMMSSZ` (years 1950..2049) and GeneralizedTime
  `YYYYMMDDHHMMSSZ`, no fractions, no offsets, `Z` required; month/day checked against
  the calendar (leap years), `HH <= 23`, `MM <= 59`, `SS <= 59`. RFC 5280 §4.1.2.5:
  dates in 1950..2049 MUST be UTCTime, so a GeneralizedTime in that range is rejected.
  A time is represented as seconds since 0000-03-01 (proleptic Gregorian) so that every
  representable date is a non-negative `U64` and the order of `U64` is the order of time.

Every container is read with an explicit end: an element must end exactly where its
parent ends (no trailing data at any level, including after the certificate).

## 4. Certificate (cert.clvr)

`certParse(buf, at, len)` reads exactly one certificate occupying `buf[at, at+len)` and
fills a record of offsets (into `buf`) and decoded values. Rules:

- `Certificate ::= SEQUENCE { tbs, signatureAlgorithm, signatureValue BIT STRING }`,
  nothing after it. The signature BIT STRING has 0 unused bits.
- version `[0] EXPLICIT INTEGER 2` (v3) required. v1/v2 are rejected.
- serial: INTEGER, 1..20 content octets.
- `tbs.signature` must equal `signatureAlgorithm` byte for byte.
- issuer, subject: a Name: SEQUENCE OF non-empty SET OF AttributeTypeAndValue with
  well-formed OIDs; UTF8String values must be well-formed UTF-8 (RFC 3629: no overlong
  forms, surrogates or values past U+10FFFF), PrintableString values in their alphabet
  (plus `*` and `&`, as Go accepts), IA5String 7-bit, BMPString of even length. Empty subject allowed
  only if SAN is present and critical (RFC 5280 §4.1.2.6): enforced.
- validity: two Times, `notBefore <= notAfter` checked at validation time.
- subjectPublicKeyInfo: recognised exactly (§6.1); an EC key must be a point of its curve
  with canonical coordinates; a keyUsage must fit the key (RFC 9881 for ML-DSA, RFC 8410
  for Ed25519: signature bits only; RFC 5480 for EC: no key or data encipherment); an
  unrecognised key is not an error
  at parse time (it might never be used to verify), but fails `X509_ERR_UNSUPPORTED_KEY`
  when needed.
- issuerUniqueID `[1]`, subjectUniqueID `[2]`: allowed (skipped), in order.
- extensions `[3]`: a non-empty SEQUENCE of Extension; each extension OID at most once;
  `critical` present only as TRUE. Recognised: basicConstraints, keyUsage,
  extKeyUsage, subjectAltName, nameConstraints, certificatePolicies,
  policyConstraints, inhibitAnyPolicy, policyMappings, authorityKeyIdentifier,
  subjectKeyIdentifier, cRLDistributionPoints, authorityInfoAccess, freshestCRL,
  SCT list, CT poison (critical: rejected), TLS feature. An unrecognised extension
  marked critical fails `X509_ERR_UNKNOWN_CRITICAL` (for anchors too: an anchor
  certificate's own extensions are still parsed, but only its subject, SPKI and name
  constraints are used, as webpki does).
- Each recognised extension's value must parse completely:
  - basicConstraints `SEQUENCE { cA BOOLEAN DEFAULT FALSE, pathLen INTEGER (0..MAX) OPTIONAL }`;
    pathLen 0..255 (larger is rejected); pathLen without cA is rejected (RFC 5280
    §4.2.1.9: "CAs MUST NOT include pathLenConstraint unless cA is TRUE").
  - keyUsage: NamedBitList, at least one bit set.
  - extKeyUsage: non-empty SEQUENCE OF OID.
  - subjectAltName: non-empty GeneralNames; dNSName/rfc822Name/URI are IA5String,
    iPAddress 4 or 16 octets.
  - nameConstraints: at least one of permitted/excluded present and non-empty; each
    GeneralSubtree with `minimum` absent (DEFAULT 0) and `maximum` absent; iPAddress
    constraints 8 or 32 octets with a contiguous mask (CIDR); a constraint is never
    allowed on a non-CA certificate.

## 5. Path validation (chain.clvr)

### 5.1 Inputs

- `chain`: concatenated DER certificates. The first is the end entity (EE); the rest
  form an unordered pool of candidate intermediates (at most 15).
- `anchors`: concatenated DER trust-anchor certificates (at most 64). From an anchor,
  only subject, SPKI and nameConstraints are used.
- `host`: a DNS reference id (absolute form `a.b.` allowed) or an IPv4/IPv6 address in
  text form; empty means "no name check".
- `now`: Unix seconds.
- `purpose`: serverAuth (default), clientAuth, or none.

### 5.2 Search

Depth-first search, iterative (no recursion: `@noabort(strict)` forbids it), from the EE
towards an anchor, trying anchors before intermediates at each level (webpki's order).
At most 6 intermediates in a path (webpki's `MAX_SUB_CA_COUNT`). A candidate issuer
must have `subject == child.issuer` bytewise, and may not repeat a (subject, SPKI) pair
already on the path. Budgets: 100 signature verifications, 200,000 search steps,
250,000 name-constraint comparisons; exhausting any fails with its own error (DoS
resistance; the same numbers as webpki). A verified (child, issuer) signature is cached
for the duration of the call, so backtracking never verifies the same signature twice.

### 5.3 Per-certificate checks (issuer-independent; on push)

- `notBefore <= notAfter`, `notBefore <= now <= notAfter`.
- EE: basicConstraints cA must be FALSE/absent. Issuer: cA TRUE required.
- pathLen: with `k` intermediates already below this CA, `k <= pathLen` (§7 law
  `pathlen_monotone`: remaining depth strictly decreases along a valid path).
- extKeyUsage: if present it must contain the purpose OID (for EE and CAs alike — the
  "EKU chaining" every browser enforces); anyExtendedKeyUsage does *not* satisfy it
  (webpki behaviour).
- Issuer keyUsage: if present, keyCertSign must be set (RFC 5280 §6.1.4 (n)). EE
  keyUsage is not checked (webpki and Go do not; it is a TLS-handshake concern).

### 5.4 When an anchor is reached

1. Every signature on the path verifies (anchor key over the top certificate, each
   certificate's key over the one below). Signature algorithm and key algorithm must be
   compatible (§6.1).
2. Name constraints of the anchor and of every intermediate apply to every certificate
   below it (§5.5), except that self-issued intermediates are exempt as subjects
   (RFC 5280 §6.1.3 (b)), the EE never.
3. The EE's SAN matches `host` (§5.5), when given.

The first path passing all three is accepted. Otherwise the search continues; if every
path fails, the error of the deepest failing attempt is returned (webpki's
"most specific" rule, approximated).

### 5.5 Names (names.clvr)

- **DNS ids.** The mozilla::pkix rules webpki uses: labels of LDH plus `_`, 1..63
  octets, no leading/trailing hyphen, total at most 253, last label not all-numeric.
  Presented ids (SAN dNSName) may have a wildcard only as the entire leftmost label
  `*`, followed by at least two labels, and may not be absolute. Reference ids may be
  absolute. Case-insensitive (ASCII). A wildcard matches exactly one non-empty label.
- **IP.** The reference text is parsed (IPv4 dotted-quad, no leading zeros; IPv6
  with `::`); it matches a SAN iPAddress of the same length bytewise. A DNS reference
  never matches an iPAddress SAN and vice versa.
- **Name constraints** (RFC 5280 §4.2.1.10), applied to every SAN entry of each
  certificate below the constraining CA, and to its subject DN:
  - dNSName: a constraint `example.com` matches `example.com` and any
    `*.example.com` name at a label boundary; `.example.com` matches proper
    subdomains only; the empty constraint matches everything. Wildcard SANs:
    permitted subtrees must contain *every* expansion (a wildcard SAN is in a
    permitted subtree only if `*.rest` with `rest` within it); excluded subtrees
    reject a wildcard any of whose expansions would be excluded (CVE-2025-61727
    semantics).
  - iPAddress: `(addr & mask) == (base & mask)` with the same address family.
  - directoryName: the constraint's RDN sequence is a prefix of the subject's
    (bytewise per RDN). Applied to the subject DN.
  - rfc822Name, URI, otherName and other forms: a constraint of a form that is present
    in the certificate but not implemented here fails `X509_ERR_NAME_CONSTRAINTS`
    (conservative, as webpki).
  - Permitted: for each name form that has permitted constraints, each name of that form
    must match at least one. Excluded: no name may match any.

### 5.6 Deliberate differences from rustls-webpki

Each row is a rule a CA must follow under RFC 5280 or the CA/Browser Forum Baseline
Requirements that webpki does not check; clever-x509 does, so a certificate that breaks
it is refused. x509-limbo expects the refusal in every row that it tests.

| here | webpki | source |
|---|---|---|
| a CA's keyUsage must be present and assert keyCertSign | KU ignored | RFC 5280 §4.2.1.3, §6.1.4 (n) |
| pathLenConstraint only with keyCertSign; keyCertSign only with cA | not checked | §4.2.1.9 |
| a CA's basicConstraints must be critical; a CA's subject non-empty | not checked | §4.2.1.9, §4.1.2.6 |
| SKI in every CA, AKI keyIdentifier in every certificate not self-issued | not checked | §4.2.1.1, §4.2.1.2 |
| trust anchors: valid at `now`, CA, unknown critical extensions refused, no EKU, pathLen applied, CABF AKI rules | only subject, key, NC used | §6.1 inputs as OpenSSL and Go apply them; CABF 7.1.2.1 |
| the end entity: extKeyUsage present, non-critical, without anyExtendedKeyUsage | EKU optional | CABF 7.1.2.7.6, 7.1.2.7.10 |
| the end entity's key: one this verifier supports (no DSA, P-192, RSA < 2048 or not a multiple of 8) | not checked | CABF 6.1.5 |
| serial numbers positive (path certificates) | lenient | §4.1.2.2 |
| no '_' in DNS names; no leading '.' in a dNSName constraint | allowed | §4.2.1.6, §4.2.1.10 |
| critical SAN only with an empty subject; nameConstraints only in a CA | not checked | §4.2.1.6, §4.2.1.10 |
| proper directoryName constraints | any excluded DN constraint rejects all; permitted never matches | §4.2.1.10 |
| non-minimal / negative-zero INTEGERs, BOOLEAN not `FF`, DEFAULT encoded, trailing bits | some accepted | DER (X.690 §10-11) |
| GeneralizedTime before 2050 rejected | accepted | §4.1.2.5 |
| policyConstraints refused (policies are not processed) | refused when critical | §4.2.1.11 |
| non-critical nameConstraints accepted and enforced | same | CABF (RFC 5280 says critical) |

Where limbo holds one certificate to two profiles with opposite answers, clever-x509
follows the CA/Browser Forum one. The rules most likely to refuse a certificate a lenient
verifier accepts are the leading-'.' constraint (common in private CAs, refused by RFC
5280 and by limbo) and the end-entity EKU requirement.

## 6. Signatures (sig.clvr, rsa.clvr, p256.clvr, ed25519.clvr)

### 6.1 Algorithms (exact AlgorithmIdentifier DER, as webpki matches them)

| signature algorithm | key (SPKI) |
|---|---|
| Ed25519 `1.3.101.112`, no parameters | Ed25519 (32-byte key) |
| ecdsa-with-SHA256 / SHA384 / SHA512, no parameters | id-ecPublicKey + prime256v1 or secp384r1, uncompressed point |
| sha256/384/512WithRSAEncryption, NULL or absent parameters (RFC 4055 §5) | rsaEncryption + NULL, `RSAPublicKey` |
| RSASSA-PSS with SHA-256/384/512, MGF1 with the same hash, salt = hash length (the three exact encodings) | rsaEncryption |
| ML-DSA-44/65/87 (`2.16.840.1.101.3.4.3.17/18/19`), no parameters | the same OID, key 1312/1952/2592 octets |

### 6.2 RSA

Modulus 2048..8192 bits, odd, minimally encoded positive INTEGER; public exponent odd,
`3 <= e < 2^33`. Signature exactly modulus length, value `< n`. `s^e mod n` by Montgomery
multiplication (CIOS, 64-bit limbs, `mulWide`) over fixed `Array<U64, 128>`; the encoded
message is then compared against the one rebuilt from the hash (PKCS#1 v1.5: the exact
DigestInfo prefix) or checked per RFC 8017 §9.1.2 (PSS: MGF1, top bits, salt length).
Everything is public: no constant-time requirement, but no data-dependent memory access
outside bounds either (it is all guarded).

### 6.3 ECDSA / Ed25519

clever-tls13's verified routines: ECDSA signature `SEQUENCE { r, s }` strict DER, both in
`[1, n-1]`; Ed25519 per RFC 8032 (canonical `s < L`, canonical point encodings).

### 6.4 ML-DSA hook

ML-DSA keys and signatures are recognised and size-checked. Verification is *deferred*:
with the `X509_F_DEFER_PQ` flag, a path whose only unverified signatures are ML-DSA is
returned as `X509_PENDING_PQ` and the `pending` output buffer lists, per signature,
`(alg, tbs offset, tbs length, sig offset, sig length, key offset, key length)` into the
caller's `chain`/`anchors` buffers. The caller verifies them with its ML-DSA
implementation (e.g. OpenSSL 3.5+ `EVP_PKEY_verify_message`) and accepts the path only if
all succeed. Without the flag, an ML-DSA signature fails `X509_ERR_UNSUPPORTED_SIG`.
The search does not explore alternatives behind a deferred signature (a deferred
signature is assumed valid only for the returned path).

## 7. Laws (proven by the Clever kernel)

Every law is `proof by bv`: bit-blasted, decided by a SAT solver, the LRAT certificate
checked by the Clever kernel. No `sorry`, no Lean escape hatch, no axioms. Each law is
about a function the parser or verifier calls, not about a separate model.

| module | law | statement |
|---|---|---|
| der | `der_len_minimal` | an accepted length field has the header length of its form and a value in that form's minimal range |
| der | `der_len_roundtrip`, `der_len_unique` | decoding the encoder's octets gives the length back; whatever the decoder accepts is exactly the encoder's octets for the length it decodes to (no length has two encodings) |
| der | `der_len_short`, `der_short_fits` | derAt's short-form fast path is derLenField's first case with derFits's bound |
| der | `der_fits_in_range` | an accepted element ends within `[p, end]`, without wrap-around |
| der | `der_tag_low` | an accepted tag is one octet in low-number form |
| der | `der_int_minimal`, `der_int_complete` | an INTEGER is accepted exactly when its first nine bits are not all equal (no redundant sign octet) |
| der | `der_int_value` | the big-endian accumulation is the positional value |
| der | `oid_arc_minimal`, `oid_arc_value` | an accepted sub-identifier has no leading 0x80 octet, so arcs have one encoding; an n-octet arc is below 2^(7n) |
| der | `utf8_two`, `utf8_three`, `utf8_four`, `utf8_no_stray` | the UTF-8 step function accepts exactly the shortest encodings of non-surrogate code points up to U+10FFFF, and no stray continuation octet |
| der | `validity_window` | the validity check is exactly `nb <= now <= na` |
| der | `time_next_day`, `time_next_month`, `time_next_year`, `time_within_day` | the date → seconds map is contiguous across days, months and years, and within a day ordered by (h, m, s): with the month lengths, it is strictly increasing over valid times, so the order of `U64` is the order of time |
| names | `dns_lower_ascii`, `dns_lower_idem`, `dns_eqfold_exact`, `dns_dot_rigid` | case folding changes only A..Z, is idempotent, identifies exactly a letter with its other case, and never matches '.' with anything else |
| names | `wc_step_empty_label`, `wc_step_dot_ends`, `wc_step_end_fails`, `wc_step_final` | the wildcard's skip step by step (an empty first label fails; '.' after a label ends it; the reference's end fails; end states stay) |
| names | `wildcard_one_label`, `wildcard_complete` | run as dnsMatch runs it (over every reference of up to four octets), the skip succeeds exactly over one non-empty first label |
| names | `nc_dns_boundary`, `nc_dns_all_only_empty` | a dNSName constraint match starts at a label boundary; only the empty constraint matches everything |
| names | `ip_constraint_mask`, `ip_mask_prefix` | an IP constraint match is equality under the mask; a mask octet is accepted exactly when it is a prefix of ones |
| chain | `pathlen_count_step`, `pathlen_monotone`, `pathlen_zero`, `pathlen_exact` | the count of intermediates below a CA grows by one exactly at a non-self-issued certificate; a pathLen met by a longer tail is met by every shorter one; pathLen 0 admits none, L admits exactly L |
| chain | `err_most_specific` | the error kept is one of the two, never less specific than either |

The string laws are stated over the matcher's own step functions; where a law composes
steps (the wildcard), the general case follows by induction from the per-step laws, and
the composition is checked exhaustively over bounded lengths.

## 8. Testing

- `tests/run.sh` (the gate): `clever check`; `clever prove` of every module with laws
  (all proven); `@noabort` obligations exactly as `tests/noabort.expect`;
  `--require-noabort` for C and both wasm routes; no trap instruction in the C, none
  reachable in either wasm (`tools/wasm_traps.py`); no trap site (`tools/sites.py`);
  unit tests; x509-limbo; Wycheproof (RSA PKCS#1/PSS, ECDSA P-256, Ed25519); the
  differential corpus; fuzzing under ASan/UBSan; include/ current.
- Differential: one C driver links `out/dist/clever_x509.c`, OpenSSL 4.1.0
  (`X509_verify_cert` with `X509_V_FLAG_X509_STRICT` and partial-chain off) and
  rustls-webpki (a Rust staticlib); Go `crypto/x509` runs as a subprocess over the same
  corpus. Every case's verdicts are compared; disagreements are bucketed by the reason
  each side gives, and each bucket is resolved as *ours wrong* (fixed), *intended*
  (§5.6), or *theirs wrong* (→ responsible disclosure, §10).
- Fuzzing: mutation of real and generated chains (bit flips, length-byte surgery,
  tag swaps, element duplication/removal, re-signing so mutations survive the signature
  check), ≥ 200,000 cases, Clever under ASan/UBSan, all four implementations compared.

## 9. Benchmarks

`bench/run.sh`: one process, the same DER bytes, warm caches, the median of 15 rounds:

- single certificate parse (Clever `x509_parse`; OpenSSL `d2i_X509`; webpki
  `EndEntityCert::try_from`),
- 3-certificate WebPKI chain verification (EE ← intermediate ← root, `now` fixed,
  host checked) for Ed25519, P-256 and RSA-2048 chains,
- wasm: `--direct` against LLVM.

Reported in BENCHMARKS.md with every loss shown.

## 10. Responsible disclosure

Any crash, memory error, bypass or spec divergence found in OpenSSL, BoringSSL,
rustls-webpki, x509-parser or Go `crypto/x509` is written up only in the maintainers'
private disclosure channel, outside this repository: never in it, its commits, docs or
tests. The differential harness writes raw disagreements to `out/` (ignored by git);
triage moves any upstream-bug candidate out of `out/` into that private channel.
