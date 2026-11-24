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
  - Clever: `dns_verify_rrsig` with its own portable crypto (no assembly, no hardware intrinsics beyond the compiler's).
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
- Unbound and BIND 9: they ship no packet parser or validator one can call on a buffer apart from a running resolver, and I did not build one.
- The Wasm modules: there is no comparable Wasm baseline here.
- Whole-chain validation (`dns_chain_verify`): no reference does the same work through one call.

## Results

**parse, answer.bin** (median of 15 rounds; ns per operation, min..max)

| implementation | median ns | spread | clever vs it | clever+expand vs it |
|---|---:|---:|---|---|
| clever | 240.6 | 237..245 |  |  |
| clever+expand | 648.7 | 639..657 |  |  |
| hickory | 1143.6 | 1122..1159 | 4.75x (win) | 1.76x (win) |
| ldns | 989.1 | 952..1035 | 4.11x (win) | 1.52x (win) |
| knot | 905.3 | 874..927 | 3.76x (win) | 1.40x (win) |
| c-ares | 2323.6 | 2235..2372 | 9.66x (win) | 3.58x (win) |

**parse, corpus** (median of 15 rounds; ns per operation, min..max)

| implementation | median ns | spread | clever vs it | clever+expand vs it |
|---|---:|---:|---|---|
| clever | 177.4 | 172..215 |  |  |
| clever+expand | 514.8 | 487..536 |  |  |
| hickory | 1127.0 | 1106..1430 | 6.35x (win) | 2.19x (win) |
| ldns | 1680.8 | 1638..1788 | 9.47x (win) | 3.27x (win) |
| knot | 923.0 | 907..965 | 5.20x (win) | 1.79x (win) |
| c-ares | 1972.5 | 1894..2142 | 11.12x (win) | 3.83x (win) |

**parse, query.bin** (median of 15 rounds; ns per operation, min..max)

| implementation | median ns | spread | clever vs it | clever+expand vs it |
|---|---:|---:|---|---|
| clever | 11.6 | 11..14 |  |  |
| clever+expand | 18.6 | 18..20 |  |  |
| hickory | 102.8 | 102..108 | 8.85x (win) | 5.54x (win) |
| ldns | 131.2 | 129..135 | 11.29x (win) | 7.07x (win) |
| knot | 99.8 | 97..103 | 8.59x (win) | 5.38x (win) |
| c-ares | 283.1 | 276..288 | 24.36x (win) | 15.26x (win) |

**parse, signed.bin** (median of 15 rounds; ns per operation, min..max)

| implementation | median ns | spread | clever vs it | clever+expand vs it |
|---|---:|---:|---|---|
| clever | 285.8 | 281..338 |  |  |
| clever+expand | 784.1 | 777..855 |  |  |
| hickory | 2093.2 | 2074..2239 | 7.32x (win) | 2.67x (win) |
| ldns | 2934.2 | 2877..3182 | 10.27x (win) | 3.74x (win) |
| knot | 1346.9 | 1316..1500 | 4.71x (win) | 1.72x (win) |
| c-ares | 3367.9 | 3335..3724 | 11.78x (win) | 4.30x (win) |

**parse+encode, answer.bin** (median of 15 rounds; ns per operation, min..max)

| implementation | median ns | spread | clever vs it | clever+expand vs it |
|---|---:|---:|---|---|
| clever | 1328.7 | 1277..1381 |  |  |
| hickory | 2619.8 | 2580..2776 | 1.97x (win) |  |
| ldns | 5949.9 | 5718..6080 | 4.48x (win) |  |

**parse+encode, corpus** (median of 15 rounds; ns per operation, min..max)

| implementation | median ns | spread | clever vs it | clever+expand vs it |
|---|---:|---:|---|---|
| clever | 1065.9 | 1026..1314 |  |  |
| hickory | 2680.8 | 2633..2973 | 2.52x (win) |  |
| ldns | 5665.7 | 5514..5778 | 5.32x (win) |  |

**parse+encode, query.bin** (median of 15 rounds; ns per operation, min..max)

| implementation | median ns | spread | clever vs it | clever+expand vs it |
|---|---:|---:|---|---|
| clever | 187.5 | 178..202 |  |  |
| hickory | 273.8 | 268..281 | 1.46x (win) |  |
| ldns | 591.5 | 576..612 | 3.15x (win) |  |

**parse+encode, signed.bin** (median of 15 rounds; ns per operation, min..max)

| implementation | median ns | spread | clever vs it | clever+expand vs it |
|---|---:|---:|---|---|
| clever | 1406.9 | 1380..1985 |  |  |
| hickory | 4483.1 | 4405..4551 | 3.19x (win) |  |
| ldns | 8890.9 | 8552..9300 | 6.32x (win) |  |

**verify, alg13** (median of 15 rounds; ns per operation, min..max)

| implementation | median ns | spread | clever vs it | clever+expand vs it |
|---|---:|---:|---|---|
| clever | 35743.2 | 35205..39452 |  |  |
| hickory | 28119.3 | 27814..28591 | 0.79x (loss) |  |
| ldns | 40511.4 | 39980..41207 | 1.13x (win) |  |

**verify, alg15** (median of 15 rounds; ns per operation, min..max)

| implementation | median ns | spread | clever vs it | clever+expand vs it |
|---|---:|---:|---|---|
| clever | 16614.6 | 16393..18671 |  |  |
| hickory | 19377.9 | 19227..20954 | 1.17x (win) |  |
| ldns | 42118.7 | 41584..43186 | 2.54x (win) |  |

**verify, alg8** (median of 15 rounds; ns per operation, min..max)

| implementation | median ns | spread | clever vs it | clever+expand vs it |
|---|---:|---:|---|---|
| clever | 26113.5 | 25959..29534 |  |  |
| hickory | 11220.6 | 10961..16463 | 0.43x (loss) |  |
| ldns | 16190.2 | 16054..17997 | 0.62x (loss) |  |

Tally, `clever+expand` against each other implementation and input: 16 wins, 0 ties, 0 losses

Tally, `clever` against each other implementation and input: 27 wins, 0 ties, 3 losses

## Reading it honestly

- **Parsing wins everywhere, but the work isn't the same.** Bare `dns_parse` is 3.8–24× faster than the others in this run. It checks more than any of them do (see the reference comparison in the gate), but it builds an index of offsets, not owned records. `clever+expand` does that extra work as well: it decompresses every name and expands every RDATA. It is still faster in every case, by 1.4× (knot, answer.bin) to 15× (c-ares, query). knot's build is Homebrew's generic one, so its numbers may understate a `-mcpu=native` libknot.
- **Re-encoding wins too:**
  - 1.5–3.2× against hickory and 3.2–6.3× against ldns;
  - Clever's encoder writes from the index into a caller buffer, with a fixed hash table for compression targets;
  - the others serialize their owned records.
- **Signature verification is mixed:**
  - *Ed25519:* Clever wins, 1.17× against hickory/ring and 2.5× against ldns/OpenSSL.
  - *ECDSA P-256:* Clever loses to ring, 0.79×. ring's P-256 is hand-written assembly; Clever's is portable code with no `unsafe`. Clever beats OpenSSL by 1.13× (through ldns).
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
