# clever-dns

A strict DNS wire parser and encoder (RFC 1035, 3597, 6891) and a DNSSEC validator
(RFC 4033-4035, 5155, 6840; Ed25519, ECDSA P-256, RSA/SHA-256, RSA/SHA-512) written in
[Clever](../cleverlang), compiled to one C file and to WebAssembly by two routes.
docs/DESIGN.md is the contract; BENCHMARKS.md has the measurements.

```
include/clever_dns.h           the exports' prototypes (checked in)
out/dist/clever_dns.c          clever c --require-noabort   (tools/dist.sh; not checked in)
out/dist/clever_dns.wasm       clever wasm --direct         (Clever's verified Wasm emitter)
out/dist/clever_dns.llvm.wasm  clever wasm                  (the LLVM route)
```

Native libraries come straight from LLVM IR: from the repository root,
`CLEVER_CACHE=$PWD/net/dns/vendor python3 tools/ffi/ship.py net/dns` (the pinned `crypto`
dependency is in that store).

## What it does

| export | |
|---|---|
| `dns_parse(msg, index)` | the whole message checked (§3: every byte accounted for, loop-proof names, strict RDATA forms, OPT rules, types) into an index of 16-octet records of offsets |
| `dns_name_read`, `dns_name_cmp`, `dns_rdata_expand` | names out uncompressed (case kept or folded), the RFC 4034 canonical order, RDATA with names expanded |
| `dns_build_query`, `dns_encode` | a query with EDNS; a parsed message written again, compressed |
| `dns_verify_rrsig`, `dns_ds_match`, `dns_key_tag`, `dns_alg_verify` | one RRSIG over its canonical RRset under one DNSKEY; DS digests 1/2/4; key tags |
| `dns_denial` | the NXDOMAIN / NODATA / insecure proof NSEC or NSEC3 records make |
| `dns_chain_verify` | from trust-anchor DS records down a chain of responses to the final answer (or its proven denial), with a 64-check KeyTrap budget |

No allocation anywhere: the caller owns every buffer (`dns_index_len()`,
`dns_work_len()` octets).

## What is checked, and how

- **Total.** Every export is `@noabort(strict)`, proven by the compiler: no input makes it
  trap, allocate, recurse or call the host. No `unsafe`. No trap site in `src/` for C or
  Wasm, none in the emitted C, none reachable from an export in either Wasm module.
  `CLEVER_TV=strict`.
- **Laws** (`src/laws.clvr`, kernel-checked `proof by bv`, no `sorry`), per family the brief
  named:
  - *compression-pointer termination and non-looping*: **proved** for the decoder's step
    (every step strictly decreases a measure, every pointer goes below its fragment's
    start), on every input; the loop is a bounded `for` over that step.
  - *label and name length bounds*: **proved** for the step (63-octet labels, 255-octet
    names, label types 01/10 refused).
  - *canonical name order, transitivity and antisymmetry*: **step-proved**: the comparison
    is one fold of a step whose invariants are kernel-proven for all values; the induction
    over the loop's positions is argued (docs/DESIGN.md §7), not machine-checked. Tested on
    200,000 pairs and every triple of a pool.
  - *RR wire round trip*: **proved** for the pointer word (it reads back through the
    decoder's step); the whole round trip is **tested** on every accepted message of every
    run, natively and in both Wasm modules, and its output is parsed by the reference
    libraries.
  - *DNSSEC RRset canonical sorting*: the comparison it sorts by is **step-proved** as
    above; the sort and deduplication are **tested** (signed sets with duplicates, in every
    order, verified against dnspython's signatures).
  - plus RFC 1982 serial arithmetic, the validity window and the key tag formula, proved.
  These are Clever-kernel proofs (`clever prove`: LRAT certificates checked by Clever's
  kernel). `clever prove --via lean` (Lean 4.34.0, `bv_decide`) proves 16 of the 28 again
  against Lean's model of the code (11 of those through `bv_decide`'s native evaluation, so
  trusting Lean's compiler too); for the other 12 (the four decoder-step laws, `cmp_trans`,
  six lex-step laws, `serial_rfc1982`) `bv_decide` stops at a "potentially spurious
  counterexample" (its abstraction, not a refutation): those rest on Clever's kernel alone.
  None disagree. Why `bv_decide` abstracts those I have not determined (several have no
  width conversions in them, so it is not only conversions).
- **Differential.** The parser against an independent Python model (exactly, error code
  and position included), natively, under ASan/UBSan and in both Wasm builds; against
  hickory-proto, ldns, libknot and c-ares where they and the model both accept. DNSSEC
  against zones signed by dnspython, the RFC 8080 (erratum 4935) / 6605 / 5702 examples,
  and the RFC 4035 / 5155 Appendix B responses.
- **Disclosure.** Anything found in a reference library is kept out of this repository
  and goes to a private inbox for coordinated disclosure.

## Building and testing

```
tools/fetch_deps.sh              # the pinned compiler, the Python venv, the ldns / c-ares tarballs
tests/run.sh                     # the gate (heavy steps take the host lock, tools/heavy.sh)
tests/run.sh --full              # 210,000 parser cases with the reference libraries
tools/heavy.sh bench/run.sh build && tools/heavy.sh bench/run.sh run 15
```

Needs clang, node, python3, cargo, curl, Homebrew's cmake, wabt, ldns, knot, gnutls and openssl@3.

Under ASan/UBSan in the reference comparison: Clever, ldns and c-ares (built from source by
`bench/build_refs.sh san`). hickory-proto is linked as a release staticlib and libknot is
Homebrew's build, so neither is sanitized.
