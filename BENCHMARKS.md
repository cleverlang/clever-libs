# Benchmarks

Measured 2026-11-24 on an Apple M5 Max (18 cores, 48 GB), macOS, with other sessions' work
paused by the host lock (`tools/heavy.sh`). Reproduce with
`tools/heavy.sh bench/run.sh build && tools/heavy.sh bench/run.sh run 15`. The tables
below are `bench/report.py`'s output for that run, unedited.

## What runs

| | build | what one operation does |
|---|---|---|
| **clever** | `dist/clever_dns.c`, Apple clang 21, `-O3 -mcpu=native` | `dns_parse`: every byte of the message checked (§3 of docs/DESIGN.md: names, every RDATA form, OPT rules, counts, no trailing bytes) into a caller-owned index of offsets. No allocation. |
| **clever+expand** | same | `dns_parse`, then every owner name decompressed (`dns_name_read`) and every RDATA expanded with its names uncompressed (`dns_rdata_expand`): the nearer comparison with a library that builds owned records |
| **hickory** | hickory-proto 0.26.3, rustc 1.98.1, `--release`, `lto = "fat"`, `-C target-cpu=native`, `dnssec-ring` | `Message::from_vec` (owned, typed records) |
| **ldns** | ldns 1.9.2 from source, `-O3 -mcpu=native`, OpenSSL 3.5.9 (Homebrew) | `ldns_wire2pkt` then `ldns_pkt_free` |
| **knot** | libknot 3.6.2, **Homebrew's build** (not rebuilt with `-mcpu=native`) | copy into a writable buffer (libknot parses in place), `knot_pkt_new` + `knot_pkt_parse` + free |
| **c-ares** | c-ares 1.34.9 from source, `-O3 -mcpu=native` | `ares_dns_parse` then destroy |

- **parse+encode**: parse, then write the message again with name compression:
  - `dns_encode` from Clever's index;
  - `Message::to_vec` for hickory;
  - `ldns_pkt2wire` for ldns.
- **verify**: one RRSIG over a two-record A RRset under its DNSKEY. Both messages are parsed beforehand, so each side does the canonical form, the sort, the hash and the signature check.
  - The algorithms: 8 = RSA/SHA-256 with a 2048-bit key and e = 65537; 13 = ECDSA P-256/SHA-256; 15 = Ed25519.
  - Clever: `dns_verify_rrsig` with its own crypto in Clever (no assembly; SHA-256/512 use the ARMv8 SHA instructions, `-DCLEVER_NO_HW` turns them off; the multi-precision and curve arithmetic is portable C).
  - hickory: `verify_rrsig` through ring, which has hand-written assembly.
  - ldns: `ldns_verify_rrsig_keylist_time` through OpenSSL, which also has assembly.

The inputs (`bench/vectors/`, made by `bench/vectors.py` and committed):

| input | contents |
|---|---|
| `query.bin` | an AAAA query with EDNS and DO |
| `answer.bin` | a CNAME chain, four A records, three NS, glue A and AAAA, OPT |
| `signed.bin` | about 1.5 KB: MX, TXT and NS RRsets each with an Ed25519 RRSIG, plus an NSEC3 record and its RRSIG |
| `corpus` | 1000 generated messages of every supported type (`tests/corpus.py`), each accepted by every implementation; the per-operation time is the mean over the corpus |

Each round runs every implementation once on every workload, in rotating order. Each run is calibrated to about 20 ms. There are 15 rounds; the tables give the median and the min..max spread.

A ratio is the other side's time divided by Clever's, so above 1 means Clever is faster. It counts as a win or a loss only when it is outside half the two spreads' relative widths added together; otherwise it is a tie.

**Not measured:**
- Unbound and BIND 9: not built or measured here.
- The Wasm modules: there is no comparable Wasm baseline here.
- Whole-chain validation (`dns_chain_verify`): no reference does the same work through one call.

## Results

**parse, answer.bin** (median of 15 rounds; ns per operation, min..max)

| implementation | median ns | spread | clever vs it | clever+expand vs it |
|---|---:|---:|---|---|
| clever | 238.5 | 228..288 |  |  |
| clever+expand | 641.2 | 620..732 |  |  |
| hickory | 1137.5 | 1115..1234 | 4.77x (win) | 1.77x (win) |
| ldns | 979.2 | 963..1054 | 4.11x (win) | 1.53x (win) |
| knot | 897.4 | 876..916 | 3.76x (win) | 1.40x (win) |
| c-ares | 2382.4 | 2302..2583 | 9.99x (win) | 3.72x (win) |

**parse, corpus** (median of 15 rounds; ns per operation, min..max)

| implementation | median ns | spread | clever vs it | clever+expand vs it |
|---|---:|---:|---|---|
| clever | 176.1 | 170..190 |  |  |
| clever+expand | 507.2 | 484..539 |  |  |
| hickory | 1115.4 | 1087..1171 | 6.33x (win) | 2.20x (win) |
| ldns | 1678.5 | 1640..1735 | 9.53x (win) | 3.31x (win) |
| knot | 912.3 | 839..998 | 5.18x (win) | 1.80x (win) |
| c-ares | 1992.2 | 1900..2120 | 11.31x (win) | 3.93x (win) |

**parse, query.bin** (median of 15 rounds; ns per operation, min..max)

| implementation | median ns | spread | clever vs it | clever+expand vs it |
|---|---:|---:|---|---|
| clever | 11.5 | 11..12 |  |  |
| clever+expand | 18.4 | 18..19 |  |  |
| hickory | 101.0 | 100..111 | 8.77x (win) | 5.50x (win) |
| ldns | 134.5 | 128..153 | 11.67x (win) | 7.32x (win) |
| knot | 100.2 | 94..103 | 8.70x (win) | 5.45x (win) |
| c-ares | 280.6 | 271..322 | 24.36x (win) | 15.27x (win) |

**parse, signed.bin** (median of 15 rounds; ns per operation, min..max)

| implementation | median ns | spread | clever vs it | clever+expand vs it |
|---|---:|---:|---|---|
| clever | 280.3 | 268..338 |  |  |
| clever+expand | 776.9 | 761..842 |  |  |
| hickory | 2112.3 | 2071..2131 | 7.53x (win) | 2.72x (win) |
| ldns | 2922.8 | 2892..3003 | 10.43x (win) | 3.76x (win) |
| knot | 1320.1 | 1300..1363 | 4.71x (win) | 1.70x (win) |
| c-ares | 3399.5 | 3248..3646 | 12.13x (win) | 4.38x (win) |

**parse+encode, answer.bin** (median of 15 rounds; ns per operation, min..max)

| implementation | median ns | spread | clever vs it | clever+expand vs it |
|---|---:|---:|---|---|
| clever | 1311.3 | 1257..1432 |  |  |
| hickory | 2593.7 | 2551..2717 | 1.98x (win) |  |
| ldns | 5991.5 | 5708..6493 | 4.57x (win) |  |

**parse+encode, corpus** (median of 15 rounds; ns per operation, min..max)

| implementation | median ns | spread | clever vs it | clever+expand vs it |
|---|---:|---:|---|---|
| clever | 1022.3 | 993..1105 |  |  |
| hickory | 2633.3 | 2542..2832 | 2.58x (win) |  |
| ldns | 5846.2 | 5371..7970 | 5.72x (win) |  |

**parse+encode, query.bin** (median of 15 rounds; ns per operation, min..max)

| implementation | median ns | spread | clever vs it | clever+expand vs it |
|---|---:|---:|---|---|
| clever | 195.5 | 180..220 |  |  |
| hickory | 273.1 | 268..301 | 1.40x (win) |  |
| ldns | 601.7 | 583..666 | 3.08x (win) |  |

**parse+encode, signed.bin** (median of 15 rounds; ns per operation, min..max)

| implementation | median ns | spread | clever vs it | clever+expand vs it |
|---|---:|---:|---|---|
| clever | 1397.2 | 1343..1443 |  |  |
| hickory | 4486.5 | 4401..4697 | 3.21x (win) |  |
| ldns | 9202.0 | 8748..10983 | 6.59x (win) |  |

**verify, alg13** (median of 15 rounds; ns per operation, min..max)

| implementation | median ns | spread | clever vs it | clever+expand vs it |
|---|---:|---:|---|---|
| clever | 34369.8 | 34172..39961 |  |  |
| hickory | 27993.4 | 27740..30568 | 0.81x (loss) |  |
| ldns | 40254.0 | 39874..41860 | 1.17x (win) |  |

**verify, alg15** (median of 15 rounds; ns per operation, min..max)

| implementation | median ns | spread | clever vs it | clever+expand vs it |
|---|---:|---:|---|---|
| clever | 16744.8 | 16372..19233 |  |  |
| hickory | 19293.6 | 19100..21618 | 1.15x (win) |  |
| ldns | 42303.7 | 41519..46256 | 2.53x (win) |  |

**verify, alg8** (median of 15 rounds; ns per operation, min..max)

| implementation | median ns | spread | clever vs it | clever+expand vs it |
|---|---:|---:|---|---|
| clever | 25783.6 | 25706..27108 |  |  |
| hickory | 11013.3 | 10933..11732 | 0.43x (loss) |  |
| ldns | 16052.7 | 15882..16774 | 0.62x (loss) |  |

Tally, `clever+expand` against each other implementation and input: 16 wins, 0 ties, 0 losses

Tally, `clever` against each other implementation and input: 27 wins, 0 ties, 3 losses

## Reading it honestly

- **Parsing wins everywhere, but the work isn't the same.** Bare `dns_parse` is 3.8–24× faster than the others in this run. It checks every byte of the message (docs/DESIGN.md §3), but it builds an index of offsets, not owned records. `clever+expand` does that extra work as well: it decompresses every name and expands every RDATA. It is still faster in every case, by 1.4× (knot, answer.bin) to 15× (c-ares, query). knot's build is Homebrew's generic one, so its numbers may understate a `-mcpu=native` libknot.
- **Re-encoding wins too:**
  - 1.4–3.2× against hickory and 3.1–6.6× against ldns;
  - Clever's encoder writes from the index into a caller buffer, with a fixed hash table for compression targets;
  - the others serialize their owned records.
- **Signature verification is mixed:**
  - *Ed25519:* Clever wins, 1.15× against hickory/ring and 2.5× against ldns/OpenSSL.
  - *ECDSA P-256:* Clever loses to ring, 0.81×. ring's P-256 is hand-written assembly; Clever's is portable code with no `unsafe` (its window table is read directly, since a verification's inputs are public). Clever beats OpenSSL by 1.17× (through ldns).
  - *RSA/SHA-256 2048:* Clever loses, 0.43× against ring and 0.62× against OpenSSL. Both have assembly Montgomery multiplication. Clever's is portable C from proven-total code, at about 26 µs per verify, roughly 2.3× ring and 1.6× OpenSSL.
  - An earlier build was 1.2 ms per RSA verify. Every limb read went through an inline function and copied the whole 1 KB array (a code-generation pattern of the Clever compiler). Writing the index mask in place, plus a one-pass Montgomery loop, gave the 46× speed-up.
- **Tally** (bare `clever`): 27 wins, 0 ties, 3 losses. The losses are all signature verification against assembly crypto.

## What it would take to close the losses

RSA and P-256 lose on the inner multiply-accumulate loop:
- ring and OpenSSL use hand-scheduled `umulh`/`adcs` chains on AArch64;
- Clever's generated C keeps two 128-bit carry chains that clang schedules less tightly.

Options that keep the brief's rules (no `unsafe`, `@noabort(strict)`):
- a 2-limb unrolled Montgomery loop;
- a precomputed R² cached per key, which would save 5 of the 24 multiplications per RSA verify;
- for P-256, a dedicated field representation in place of the generic one shared with the x509 project.

None of these is done here.
