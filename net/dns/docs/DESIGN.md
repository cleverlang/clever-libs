# clever-dns: design

A strict DNS wire decoder and encoder (RFC 1035, RFC 3597, RFC 6891) and a DNSSEC
validator (RFC 4033/4034/4035, RFC 5155, RFC 6840) in Clever, compiled to one C file
(`out/dist/clever_dns.c` + `.h`) and to WebAssembly by both routes (Clever's verified
`--direct` emitter and LLVM). This document is the contract: the code, the laws, the tests
and the differential harnesses are checked against what is written here, and where the
implementation is narrower than the RFCs this document says so.

## 1. Goals and non-goals

**Goals**

1. *Total.* Every export is `@noabort(strict)`: the compiler proves that no input makes it
   trap (bounds, overflow, shift, division), allocate, recurse or call the host. No
   `unsafe`. No trap site in `src/` for C or Wasm (`tools/sites.py`); no trap call in the
   emitted C; no trap check reachable from an export in either Wasm module
   (`tools/wasm_traps.py`); `clever c` / `clever wasm --require-noabort`;
   `CLEVER_TV=strict` (a function the translation validator rejects is a build error).
   The vendored crypto library (cleverlang `lib/crypto` at 96856c7e) keeps ten trap sites
   in generic P-256 helpers (`window`, `lookup`, `sqrt`, ...) that no export reaches:
   `p256.clvr` replaces exactly those, and the two reachability checks above confirm it on
   the emitted C and Wasm.
2. *Strict.* A message is accepted only when every byte of it is accounted for by the
   RFCs (§3). What a lenient parser would skip or repair is an error with a specific code.
3. *Loop-proof names.* Name decompression terminates on every input by construction (a
   bounded `for` loop) *and* by a kernel-proved measure: every step strictly decreases it,
   so no input can make the decoder revisit a state (§3.2, §7).
4. *Zero allocation.* No heap anywhere. The caller owns every buffer: the message, an index
   of fixed-size records the parser fills, and a work buffer for DNSSEC canonicalisation.
5. *DNSSEC that a resolver can use.* RRSIG verification over canonical RRsets, DNSKEY/DS
   matching, chain validation from a trust anchor, and NSEC/NSEC3 denial of existence,
   with Ed25519, ECDSA P-256/SHA-256, RSA/SHA-256 and RSA/SHA-512 (§5).
6. *Proven where bugs become exploits* (§7): pointer termination, label/name bounds,
   canonical ordering, the RR wire round trip, the canonical RRset order.
7. *Differentially fuzzed* (§8) against an independent Python model, Rust hickory-proto,
   and the C libraries that build here (ldns, c-ares, libknot), under ASan/UBSan and in
   both Wasm builds.
8. *Benchmarked honestly* (§9): every win, tie and loss, with what each side does.

**Non-goals (stated, not hidden)**

- Resolution, caching, transport, TSIG/SIG(0) verification, zone files, presentation
  format. The library takes and produces wire bytes.
- DNSSEC algorithms other than 8, 10, 13 and 15 (RFC 8624 lists these as MUST/RECOMMENDED
  for validation). A signature with another algorithm is `UNSUPPORTED`, which RFC 4035
  §5.2 treats as "no usable key" (insecure), never as bogus.
- DS digest types other than 1 (SHA-1), 2 (SHA-256) and 4 (SHA-384).
- NSEC3 hash algorithms other than 1 (SHA-1), the only one defined.
- Messages above 65,535 bytes (the DNS limit) or with more than `MAX_RR` (§4) records.

## 2. Package layout

```
src/
  layout.clvr   guarded byte access (rd8/rd16/rd32, bytesEq, copies; from clever-x509)
  errors.clvr   result encoding and the E_* / V_* codes
  name.clvr     wire names: the decompression step and loop, label/name bounds, case
               folding, the canonical comparison (RFC 4034 §6.1), label offsets, suffixes
  wire.clvr     header, questions, record framing, per-type RDATA forms, OPT, the index
  encode.clvr   the writer: queries, and whole messages from an index, compressed
  hash.clvr     SHA-256/384/512 (from clever-x509 / clever-tls13); sha1.clvr: SHA-1
  ed25519.clvr  Ed25519 verification (RFC 8032, from clever-x509)
  p256.clvr     ECDSA P-256 verification (from clever-tls13, crypto's curve)
  rsa.clvr      RSA PKCS#1 v1.5 verification, 1024..4096-bit moduli (from clever-x509)
  dnssec.clvr   canonical RDATA and RRset order, the signed data, RRSIG/DNSKEY/DS checks,
               the algorithms, key tags
  denial.clvr   NSEC (RFC 4035 §5.4) and NSEC3 (RFC 5155 §8) proofs
  chain.clvr    chain validation from trust-anchor DS records
  laws.clvr     the kernel-proved laws (§7)
  api.clvr      the C / Wasm ABI
```

## 3. The wire format

### 3.1 Header and sections

A message has a 12-byte header, then QDCOUNT questions and AN/NS/ARCOUNT records. It is
accepted only if:

- every count is honoured exactly and the last record ends at the message's last byte
  (trailing bytes: `E_TRAILING`); a truncated message (TC=1) is held to the same rule;
- QDCOUNT is 0 or 1 when the opcode is QUERY (RFC 9619); other opcodes take any count;
- each record's RDLENGTH lies inside the message and its RDATA has exactly the form of its
  type (§3.4);
- there is at most one OPT record, it is in the additional section and its owner is the
  root (RFC 6891 §6.1.1); its version is reported, not judged (BADVERS is the server's
  business);
- the total number of records is at most `MAX_RR` (§4): above that, `E_TOO_MANY`;
- no record has type 0 (reserved) or a QTYPE-only type, IXFR, AXFR, MAILB, MAILA or ANY
  (251..255, RFC 6895 §3.1): `E_TYPE`.

### 3.2 Names and compression

A name is a sequence of labels ended by the zero-length root label. Its *wire length* (the
uncompressed form, root byte included) is at most 255; each label at most 63 octets
(RFC 1035 §2.3.4). A label byte with the top bits `01` or `10` (RFC 6891's extended label
types, never deployed) is `E_LABEL_TYPE`. Any octet may appear in a label.

A pointer (`11` + 14-bit offset) continues the name at an earlier offset. The decoder
reads a name as a sequence of *fragments*: the first starts where the name does; each
pointer starts a new one. **A pointer is accepted only if its target is strictly below the
start of the fragment it occurs in** (`E_POINTER`). This is stricter than "the target is
before the pointer": that rule alone lets a fragment run forward onto its own pointer and
loop. With this rule, fragment starts strictly decrease, so the number of pointers is
bounded by the message. Every compressor in practice points back at names written
earlier, which satisfy the rule.

The decoder is one `for` loop of at most `NAME_STEPS` = 256 steps (each step reads one
label or follows one pointer). Each accepted step decreases the measure

    m = fragStart * 256 + (255 - wireLen)

(a label keeps `fragStart` and adds at least one to `wireLen`; a pointer lowers
`fragStart` and keeps `wireLen`). §7 proves this for every input byte and position. A name
that needs more than 256 steps (possible only with chains of pointers to pointers) is
`E_POINTER`.

Compression is accepted in the RDATA of the RFC 1035 types only (NS, CNAME, SOA, PTR,
MX, and the obsolete MD, MF, MB, MG, MR, MINFO, each read as its name(s); RFC 3597 §4). In the RDATA of every other type (SRV, RRSIG, NSEC, SVCB, ...) a pointer
is `E_COMPRESSED`.

This departs from a SHOULD of RFC 3597 §4. That section says receivers should also
decompress names in RP, AFSDB, RT, SIG, PX, NXT, NAPTR and SRV. clever-dns refuses a pointer
in SRV, as said above, and reads the other seven as opaque. A compressed name in them is kept
as its wire octets and is not followed, so their RDATA is neither expanded nor lowercased,
and the encoder copies it verbatim.

### 3.3 Canonical names (RFC 4034 §6.1)

Case folding maps the ASCII letters A-Z to a-z and nothing else. Two names compare by
their labels from the rightmost; labels compare as octet strings after folding, the
shorter one first when one is a prefix of the other. `name.clvr` implements this on wire
names without copying them (`nameCmp`), returning -1, 0 or 1.

### 3.4 RDATA (strict forms)

| type | form |
|------|------|
| A (1) | exactly 4 octets |
| NS (2), CNAME (5), PTR (12), DNAME (39) | one name, filling the RDATA (compression: NS, CNAME, PTR) |
| SOA (6) | two names (compressible), then exactly 20 octets |
| MX (15) | 2 octets, a name (compressible) |
| TXT (16) | one or more character-strings filling the RDATA exactly |
| AAAA (28) | exactly 16 octets |
| SRV (33) | 6 octets, a name, uncompressed |
| OPT (41) | options (code, length, value) filling the RDATA exactly |
| DS (43), CDS (59) | 4 octets, a digest of >= 1 octet (its length per digest type is judged by verification, §5.4) |
| RRSIG (46) | 18 octets, then the signer name (uncompressed); the signature is the rest |
| NSEC (47) | the next name (uncompressed), a type bitmap (§3.5) |
| DNSKEY (48), CDNSKEY (60) | at least 4 octets (protocol 3 is judged by verification, RFC 4034 §2.1.2) |
| NSEC3 (50) | 5 octets, salt, hash length 1..255 and the hash, a type bitmap |
| NSEC3PARAM (51) | 5 octets, salt, nothing after |
| SVCB (64), HTTPS (65) | priority, target name (uncompressed), parameters with strictly increasing keys, each filling its length (RFC 9460 §2.2), the fixed-form keys (mandatory, alpn, no-default-alpn, port, ipv4hint, ipv6hint) of their form, key 65535 refused; parameters in the alias form (priority 0) are accepted (§2.4.2: recipients ignore them) |
| CAA (257) | flags, tag length >= 1 (RFC 8659 §4.1), tag of ASCII letters and digits, value |
| any other | opaque (RFC 3597) |

Class is not judged (CH, HS and the QCLASS values appear in real traffic), except that the
OPT record's class field is its UDP size.

### 3.5 Type bitmaps (RFC 4034 §4.1.2)

Window blocks in strictly increasing window order, each with a bitmap length 1..32 whose
last octet is not zero, filling the field exactly. An empty bitmap is allowed (an NSEC3
for an empty non-terminal).

## 4. The index (what the parser produces)

`dns_parse(msg, index)` fills `index` (caller memory, `IDX_HEAD + 16 * MAX_RR` octets,
`MAX_RR` = 512) and returns the number of records, or an error (bit 63 set, code in the
low byte, the offset of the failure in bits 8..31). Nothing points into the index from
outside; everything in it is an offset into `msg`.

Header part (`IDX_HEAD` = 32 octets, little-endian): id, flags, the four counts, the OPT
record's index + 1 (0: none), its UDP size, extended RCODE, version, DO bit, the
question's name offset, name wire length, type and class.

One 16-octet record per RR, in message order:

| off | size | field |
|-----|------|-------|
| 0 | 2 | owner name offset in `msg` |
| 2 | 2 | type |
| 4 | 2 | class |
| 6 | 2 | RDLENGTH |
| 8 | 4 | TTL |
| 12 | 2 | RDATA offset in `msg` |
| 14 | 1 | section (1 answer, 2 authority, 3 additional) |
| 15 | 1 | owner wire length - 1 (0..254) |

Once a message is indexed, every later function (canonicalisation, DNSSEC) reads names
through the same decoder, so a name that the index admits is never re-judged differently.

## 5. DNSSEC

### 5.1 Canonical form and the signed data (RFC 4034 §3.1.8.1, §6.2, §6.3)

For an RRset (records of one owner, class and type) and an RRSIG over it:

- The owner is lowercased. If the RRSIG Labels field is less than the owner's label count
  (root not counted, a leading `*` label not counted, RFC 4035 §5.3.2), the owner is the
  wildcard `*.` + its rightmost Labels labels; if Labels is greater, `E_SIG_LABELS`.
- The TTL is the RRSIG's Original TTL.
- Names in RDATA are expanded and lowercased for NS, CNAME, SOA, PTR, MX, SRV, DNAME
  (RFC 4034 §6.2 as corrected by RFC 6840 §5.1: NSEC's next name is *not* lowercased);
  RRSIG's signer name too. All other RDATA is taken as is.
- The records are sorted by their canonical RDATA as left-justified unsigned octet
  strings (shorter first on a common prefix), and exact duplicates are removed
  (RFC 4034 §6.3). The sort is an insertion sort over an index array in the work buffer,
  so equal elements cannot reorder and no comparison is made twice per pair.
- Signed data = RRSIG RDATA without the signature, signer name lowercased, then each
  record's owner | type | class | original TTL | RDLENGTH | RDATA.

All of this is built in the caller's work buffer (`WORK_LEN` octets; a set that does not
fit is `E_WORK`).

### 5.2 RRSIG checks (RFC 4035 §5.3.1)

Before any cryptography: covered type = the RRset's type; class equal; the signer name is
the owner or an ancestor of it; Labels as above; the DNSKEY's owner is the signer name,
its algorithm and key tag (RFC 4034 Appendix B, computed) match the RRSIG, its Zone Key
flag (bit 7) is set and its protocol is 3; inception <= now <= expiration in RFC 1982
serial arithmetic on 32-bit values (`now` is the caller's, there is no clock). Each failure
has its own code.

### 5.3 Algorithms

| alg | name | key form | signature |
|-----|------|----------|-----------|
| 8 | RSASHA256 | RFC 3110: exponent length (1 or 3 octets), exponent, modulus; 1024..4096 bits, exponent >= 3, odd, < 2^33 | PKCS#1 v1.5, SHA-256 DigestInfo |
| 10 | RSASHA512 | as 8 | PKCS#1 v1.5, SHA-512 |
| 13 | ECDSAP256SHA256 | 64 octets x \|\| y (RFC 6605), on the curve | 64 octets r \|\| s, 1 <= r, s < n |
| 15 | ED25519 | 32 octets (RFC 8080) | 64 octets, RFC 8032 strict (S < L, canonical A) |

### 5.4 DS (RFC 4034 §5.1.4)

digest = H(canonical owner | DNSKEY RDATA), H = SHA-1, SHA-256 or SHA-384 by digest type;
the key tag and algorithm must match as well. The DNSKEY must have the Zone Key flag.

### 5.5 Chain validation

`dns_chain_verify(chain, anchors, now, work)` takes the trust anchors as DS records of the
root (or any zone), as a message whose answer section holds them, and a sequence of
messages each prefixed by its 2-octet big-endian length, from the anchor's zone down: for each zone, a response with its DNSKEY RRset and RRSIGs, then (except for the
last zone) a response with the child's DS RRset and RRSIGs; finally the response whose
answer is to be validated. A zone's DNSKEY RRset is trusted when some DNSKEY in it
matches a trusted DS and an RRSIG over the set by that key verifies; then every key in it
is trusted to verify the next DS RRset, and so on. The final answer's RRsets are each
verified by a trusted key of the last zone.

Limits (each a stated constant, each failure a code): at most 16 zones (`V_MALFORMED`
beyond), and 64 signature checks per call in all (`CHAIN_BUDGET`, `V_BUDGET` when spent:
the KeyTrap bound, CVE-2023-50387; a response cannot make the validator try every key
against every signature). A signature is tried only with keys whose computed key tag is
its key tag.

### 5.6 Denial of existence

**NSEC (RFC 4035 §5.4).** An NSEC at owner O with next name N *covers* q when O < q < N
in canonical order, or O < q with N at or before O (the last NSEC of the zone, N the
apex). NXDOMAIN is proven by an NSEC covering q and one covering the wildcard at the
closest encloser (or matching it, the wildcard does not exist then); NODATA by an NSEC
whose owner is q and whose bitmap has neither the type nor CNAME. An NSEC whose bitmap has
NS but not SOA (a delegation's parent side) cannot prove the absence of anything under it
(RFC 6840 §4.1).

What this does not prove (it answers `V_NO_PROOF`): NODATA at an empty non-terminal
(the covering NSEC is not interpreted as one), and anything about DNAME.

**NSEC3 (RFC 5155 §8).** The hash of a name is SHA-1 iterated (iterations + 1 times over
the canonical name, then each digest, each time followed by the salt). The closest
encloser proof finds the longest ancestor of q with a matching NSEC3 and an NSEC3 that
covers the next closer name; NXDOMAIN also needs the wildcard at the closest encloser
covered; NODATA a matching NSEC3 without the type and CNAME. An NSEC3 with the Opt-Out flag
covering the next closer name proves only an insecure delegation (`INSECURE`).
Iterations above 150 make the response `INSECURE` (RFC 9276 §3.2); the salt is at most 255
octets by its wire form. Only records with the first NSEC3's parameters and zone are used
(a zone's NSEC3 records share them, RFC 5155 §7.2), so each candidate name is hashed once:
at most 128 candidates of at most 151 SHA-1 iterations, whatever the response holds
(the bound CVE-2023-50868 asks for). Not covered (`V_NO_PROOF`): wildcard NODATA and
wildcard-expanded answers under NSEC3 (RFC 5155 §8.7, §8.8).

`dns_denial` judges the logic only; the RRSIGs over the NSEC/NSEC3 records are the
caller's to verify (`dns_verify_rrsig`).

## 6. Encoding

- `dns_build_query(out, id, flags, qname, qtype, qclass, udp, do_bit)`: a query with an
  optional OPT record. `qname` is an uncompressed wire name, checked as §3.2.
- `dns_encode(out, msg, index, work)`: the message `index` describes, written again with
  compression: each owner and each compressible RDATA name is compressed against every
  suffix written so far (a table of up to 1,024 suffix offsets in the work buffer, exact
  octet match so case is kept); all other RDATA is copied, with names inside it expanded.
  The result parses to the same records: the differential driver re-encodes every
  accepted message and checks the owners (case kept), types, classes, TTLs and expanded
  RDATA. A pointer is written only to an earlier name's label below the start of the
  name being written, so the output meets §3.2's rule (law `encode_ptr_reads_back`).

## 7. Laws

`src/laws.clvr`, proven by Clever's kernel (`clever prove`; `proof by bv` bit-blasts the
claim, a SAT solver refutes its negation, and the kernel checks the LRAT certificate; no
`sorry`, no trusted shortcut). The gate fails if one is unproven. Each law is about the
function the shipped code calls (`nameStep`, `fold`, `octetCmp`, `lexAcc`, `padAt`,
`serialLt`, `sigTime`, `tagStep`), not a copy of it.

| law | what it says |
|---|---|
| `name_step_decreases` | every decoder step that does not end the name strictly decreases `fragStart * 256 + (255 - wireLen)`, for every octet pair, position, fragment start and length: no input brings the decoder back to a state |
| `name_ptr_backward` | an accepted pointer's target is below its fragment's start and becomes the next fragment's start |
| `name_label_bounds` | an accepted label is at most 63 octets, inside the buffer with the octet after it, keeps the wire length at most 254 (room for the root); the root ends a name of at most 255 |
| `name_label_types` | a label byte with top bits 01 or 10 is never accepted |
| `name_step_pack` | the step's packed result reads back its fields |
| `fold_only_letters`, `fold_idem`, `fold_eq_iff` | case folding changes exactly A-Z, is idempotent, and two octets fold equal iff equal or the same letter |
| `cmp_antisym`, `cmp_eq_iff`, `cmp_trans` | the octet comparison is a strict total order |
| `lex_start_trip`, `lex_step_trip`, `octet_trip`, `trip_transitive` | transitivity of every comparison (labels, names, RDATA): see below |
| `lex_step_antisym`, `flip_eq` | antisymmetry: the comparison step commutes with swapping operands |
| `lex_step_eq` | a comparison ends equal iff every position compared equal |
| `lex_decided`, `pad_both_past` | the comparison loops' early exits change nothing |
| `pad_order`, `pad_prefix_first` | the padding keeps octet order and sorts a proper prefix first |
| `serial_irreflexive`, `serial_asymmetric`, `serial_rfc1982` | RFC 1982 serial comparison on 32-bit values, as the RFC writes it |
| `sig_time_window` | `sigTime` is exactly inception <= now <= expiration in serial arithmetic |
| `key_tag_rfc4034` | the key tag's steps are RFC 4034 Appendix B's formula (four octets) |
| `encode_ptr_reads_back` | a pointer word the encoder writes reads back, through the decoder's own step, as a pointer to its target |

**The comparisons.** `labelCmp`, `nameCmp` and `rdataCmp` are each one fold
`st <- lexAcc(st, c(i))` over positions. `c(i)` compares position i of the two operands:
an octet + 1, or the sentinel 0 past an end; for names, a label, or the sentinel for a
missing one. For three operands, the triple of states (a:b, b:c, a:c) satisfies `trip` at
the start. `lex_step_trip` proves that a step keeps `trip` whenever the position's own
triple does, and `octet_trip` proves that for octets. By induction over the positions the
final triple satisfies `trip`, which gives transitivity (`trip_transitive`). One level up,
the per-label triples are labelCmp's results, which satisfy `trip` by the same argument.
**The step lemmas are kernel-proven for all values; the induction over the loop's
positions is the loop's structure, argued here, not machine-checked.** A data-kernel proof
of the loop itself over `Bytes` was tried, and `simp` does not get through the 64-step
unrolled loop.

**Tested, not proven.** The whole parser (against the model, §8), the encoder's round
trip, the RRset sort and deduplication (through verification of signed sets with
duplicates, in every order), denial and chains (§8), and the name order on 200,000 pairs
and every triple of a pool (`tests/name_test.py`).

## 8. Differential testing

- `tests/model.py`: an independent Python implementation of §3 and §4 (it does not
  look at the Clever code), the oracle for every run.
- `tests/difftest.py`: mutated messages (bit flips, byte insertions/deletions, pointer
  rewrites at every name, count changes, truncations, splices of two messages) from a
  seeded corpus of realistic queries and responses (including DNSSEC-signed responses).
  Each is given to Clever's C at -O2, the same under ASan/UBSan, both Wasm builds under
  `node --no-maglev`, and the reference libraries. Clever must agree with the model on
  every case, exactly (error code included). The reference libraries are compared where
  they and the model both accept: same records, same names, same RDATA.
- DNSSEC (`tests/dnssec_test.py`): zones signed by dnspython 2.8 (an independent
  implementation; Ed25519, P-256, RSA/SHA-256 and RSA/SHA-512 with 1024..4096-bit keys and
  exponents 3 and 65537), served compressed with mixed-case owners, wildcards and
  duplicate records; every (signature, key) pair's result, and mutations whose result is
  known (signature bit, RDATA, time, other key). DS for digests 1, 2 and 4.
- Denial (`tests/denial_test.py`): random zones (empty non-terminals, wildcards,
  delegations) with NSEC and NSEC3 chains built from RFC 4034 §4 / RFC 5155 §7, the
  records RFC 4035 §3.1.3 / RFC 5155 §7.2 say a server sends; with one removed there must
  be no proof. Opt-out and iterations above 150.
- Chains (`tests/chain_test.py`): 1..3 delegations, each zone its own algorithm; wrong
  anchor, broken signature, unsigned DS set, expiry, and 70 bogus signatures (the budget).
- Findings about a reference library (a crash, a hang, an acceptance the RFCs forbid, a
  disagreement with the model) are never recorded in this repository: they go to
  `~/.clever-security-inbox/<slug>/` (mode 700) for coordinated disclosure.

## 9. Benchmarks

`bench/`: the same messages and RRsets through Clever (C at -O3 -mcpu=native, and Wasm),
hickory-proto (`--release`, `-C target-cpu=native`), ldns, c-ares and libknot (built from
source at -O3 -mcpu=native), on the same core, paired rounds, medians and spread.
`BENCHMARKS.md` reports every result, and says what each side does: Clever fills an index
of offsets; hickory builds an owned `Message`; ldns allocates an `ldns_pkt`; c-ares
allocates its record structure; libknot parses into its packet structure. Where one side
does more work, an equal-work variant is shown too.
