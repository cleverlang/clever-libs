# Progress: lane 2, hardware AES-128-GCM in clever-tls

Branch `perf/hw-aes-gcm`. Round 1: "before" is commit 910c90e's engine, "after" 2ab5e63's.
Round 2: "before" is 86d80e3's engine, "after" 9efc03b's (a26aa3c). Round 3 (below
first): "before" 6562e4a's engine, "after" b6c329c's.

## Status

| step | state |
|---|---|
| 1. crypto path, baseline gate, study | done |
| 2. `TLS_AES_128_GCM_SHA256` with both groups, keys hoisted, no staging copies, interop | done |
| 3. benchmark, profile, improve | done on the Mac (noisy host, below); **rustls still leads on Zen 5** |
| R2.1 Blood 0.0.19 `pkg/tls` as a fourth benchmark column | done, both hosts, both suites |
| R2.2 curve arithmetic (fixed base, Ed25519 verification, the X25519 ladder) | done; Zen 5 handshakes 0.72 -> 0.78 and 0.80 -> 0.84 against rustls, **not flipped** |
| R2.3 ChaCha20-Poly1305 records measured (`tls13_server_suites`) | done |
| R3.1 ChaCha20-Poly1305 records, profile and improve | done: 1 KiB flipped past rustls, Blood and OpenSSL on the M5 Max; Zen 5 0.68 -> 0.86 against rustls |
| R4 short records | done: Zen 5 leads Blood at every record size; M5 AES 64 B and 16 KiB still about 4% behind |
| R3.2 interop on Zen 5 | done: **42 of 42** (OpenSSL 4.1.1, rustls), and 42 of 42 on the Mac |

## Round 4: short records (branch `perf/tls-measured-wipe`)

Receipts: `bench/results/round4-short-records.txt`. "Before" is 9a26940's source, "after"
this round's, both built with the released compiler, 0.4.2.

**The brief's premise did not hold.** Measured stack erasure is already in 0.4.2: all 8
exports that hold secrets had it in the committed `dist/`. The unreleased perf/next compiler
gives the same speed on the same source (Zen 5, blood/Clever: 64 B 0.79 and 0.76, 1 KiB 0.86
and 0.86). "Next ideas" 2 below was done already. The whole gain is from the source.

**Records** (other/Clever, above 1 Clever is faster; medians of 3 passes, ranges in the
receipts. M5 on battery at a load of 5 to 10; Zen 5 under the lock at 3 to 4)

| suite, size | M5 Blood | M5 rustls | M5 OpenSSL | Zen 5 Blood | Zen 5 rustls | Zen 5 OpenSSL |
|---|---|---|---|---|---|---|
| AES 64 B | 0.64 -> 0.96 | 1.46 -> 2.13 | 2.45 -> 3.63 | 0.79 -> **1.92** | 1.26 -> 3.02 | 2.16 -> 5.18 |
| AES 1 KiB | 0.89 -> **1.04** | 1.26 -> 1.53 | 1.51 -> 1.79 | 0.86 -> **1.16** | 0.80 -> **1.06** | 1.17 -> 1.57 |
| AES 16 KiB | 0.92 -> 0.96 | 1.27 -> 1.37 | 1.05 -> 1.10 | 0.99 -> **1.08** | 0.37 -> 0.41 | 0.38 -> 0.42 |
| AES 64 KiB | 1.01 -> 1.04 | 1.31 -> 1.35 | 1.15 -> 1.19 | 1.02 -> 1.11 | 0.37 -> 0.41 | 0.36 -> 0.39 |
| ChaCha 64 B | 0.86 -> 1.01 (tie) | 0.98 -> **1.15** | 1.70 -> 1.96 | 0.90 -> **1.13** | 1.16 -> 1.49 | 3.03 -> 3.79 |
| ChaCha 1 KiB | 1.16 -> 1.19 | 1.29 -> 1.33 | 1.26 -> 1.30 | 0.89 -> **1.17** | 0.88 -> **1.18** | 1.09 -> 1.45 |
| ChaCha 16 KiB | 1.18 -> 1.15 | 1.44 -> 1.42 | 1.32 -> 1.31 | 0.87 -> **1.06** | 0.96 -> **1.17** | 0.59 -> 0.72 |
| ChaCha 64 KiB | 1.21 -> 1.18 | 1.45 -> 1.43 | 1.36 -> 1.34 | 0.88 -> **1.08** | 0.96 -> **1.17** | 0.59 -> 0.71 |
| X25519 handshake (AES) | 1.17 -> 1.19 | 1.25 -> 1.27 | 2.87 -> 2.90 | 0.88 -> 0.88 | 0.77 -> 0.78 | 2.05 -> 2.06 |

One of the three "after" passes on Zen 5 was disturbed: its ChaCha rows fell as low as 0.84
(16 KiB) and 0.92 (64 KiB) against Blood. ChaCha bulk on the M5 lost 1 to 3%.

**What changed**
- Records under 128 bytes (AES) or up to 192 (ChaCha) have their own path with a small
  frame, so there is less stack to erase; bulk code no longer shares a frame with them.
- Small helpers are `@inline(always)`: a plain function carries a stack mark even when clang
  inlines it (`nonceByte` ran 12 of them a record). The code is then part of its caller's
  frame, which is recorded, so coverage is the same.
- GCM tail block by block, no staging buffers; the tag's AES block shares the short pass.
- Eight-lane ChaCha20 batches in the nine-block kernels: Zen 5 +16% at 1 KiB, +10% at 16 KiB.
- The content-type scan (still constant time) in 128-byte blocks.

**Still behind.** M5, Blood: AES 64 B and 16 KiB, by about 4%; at 16 KiB the constant-time
padding scan is about 6% of samples and stays. Zen 5: AES bulk (no 256/512-bit AES in the
compiler), ChaCha bulk against OpenSSL, and handshakes (ADX, next ideas 3).

Not tried: Karatsuba GHASH (by operation count no better on Arm) and two-block scalar
Poly1305 (r^2 cannot be clamped, so the 64-bit limbs overflow).

**Checks.** `tests/run.sh` on the Mac: all passed (22 laws, one new: `ctr_low_byte`; the same
18 `@noabort(strict)` exports; 34 declassifying functions, the two new ones being the short
seal and open; interop 42 of 42; dist and lock current). Zen 5: vectors, primitives with and
without hardware, engine at -O2 and under ASan/UBSan, 300,000 fuzzing cases, interop 42 of 42.
A scratch scan of 160 KiB of stack after 102 calls looked for 8-byte pieces of the key store:
none at -O2 and -O3 (4,423 with the erasure taken out). **At -O0 pieces remain, before (173
to 327) and after (191 to 372)**: an open question for the compiler, not caused by this round.

## Round 3: ChaCha20-Poly1305 records

Receipts: `bench/results/round3-chacha.txt`. The M5 Max's load average was 87 to 106 (other
agents) throughout: its absolute figures are low, its paired ratios usable; Zen 5 ran under
a host lock at a load of 3 to 4.

**Profile.** Both hosts: all of a ChaCha20 record's time is in the AEAD inlined into
`sealInto`/`openInto` (M5 1 KiB: 2,302 of about 2,490 samples); no staging copy to remove there.
Timing the kernels by size against aws-lc showed the shape: every ChaCha20 kernel call
costs about the same (Zen 5: about 190 ns for a 4-block or a 2-block call), so the cost
went up in steps: 192 -> 193 bytes 212 -> 403 ns, and a 1 KiB record with its type byte
(1,025 bytes) took four calls (a 4-block head, a 9-block chunk, a 4-block chunk, a 2-block
scalar tail for the one byte left), against aws-lc's smooth 0.3 ns a byte.

**Change.** `chacha9k`: the 9-block kernel's rounds (two 4-way vector batches plus one
scalar block) writing keystream, with Poly1305 of the previous chunk absorbed three blocks a
round inside the loop; `chachaLong` covers a message with ceil((n + 64) / 576) such calls
(the first also gives the Poly1305 key). It is used wherever that is fewer calls than the
old mix: sealing up to 4,097 bytes, opening up to 1,152 (above that the old loop's
`chacha9o`, which absorbs the very chunk it decrypts, is faster). The dispatch sits in the
exports: with it inside `sealSpans`, the unchanged 16 KiB path ran 4% slower on Zen 5.
Checked against aws-lc at 3,906 sizes and AAD lengths (seal, open, refusal of a changed
tag, erasure of the output). Tried and dropped: `chachaLong` for every size (16 KiB 6.5 ->
7.3 us on Zen 5; keystream through a buffer costs more than the old in-place chunks there),
and a variable Poly1305 count inside the round loop (a branch per block: 80 ns a call).

**Kernels, Zen 5** (ns per call; aws-lc/Clever after)

| bytes | seal before -> after | open before -> after | aws-lc/Clever, seal / open |
|---|---|---|---|
| 193 | 421 -> **301** | 403 -> **307** | 0.76 / 0.77 |
| 513 | 624 -> **482** | 597 -> **505** | 0.69 / 0.74 |
| 769 | 764 -> **556** | 623 -> **569** | 0.79 / 0.95 |
| 1,025 | 955 -> **626** | 809 -> **639** | 0.84 / 0.87 |
| 2,049 | 1,180 -> **1,092** | 1,049 -> 1,059 | 0.83 / 0.88 |
| 16,385 | 6,497 -> 6,487 | 6,618 -> 6,567 | 0.94 / 0.93 |

M5 Max, 1,025 bytes: seal 0.65 -> 0.86 / 0.92, open 0.82 -> 0.96 / 0.96 (two passes).

**Records, ChaCha20-Poly1305 suite** (other/Clever; M5: pass 1 / pass 2)

| workload | rustls, before -> after | Blood, before -> after | OpenSSL, before -> after |
|---|---|---|---|
| M5, 1 KiB | 0.833 / 0.824 -> **1.107 / 1.044** | 0.821 / 0.813 -> **1.006 / 1.013** | 0.917 / 0.902 -> **1.147 / 1.109** |
| M5, 16 KiB | 1.033 / 1.029 -> **1.076 / 1.057** | 0.910 / 0.927 -> 0.908 / 0.959 | 0.958 / 0.953 -> 0.951 / 0.964 |
| M5, 64 KiB | 0.963 / 1.036 -> **1.027 / 1.060** | 0.924 / 0.959 -> 0.936 / 0.980 | 0.921 / 0.974 -> 0.981 / 1.003 |
| Zen 5, 1 KiB | 0.682 -> 0.863 | 0.697 -> 0.882 | 0.869 -> **1.094** |
| Zen 5, 16 KiB | 0.952 -> 0.956 | 0.868 -> 0.868 | 0.589 -> 0.591 |
| Zen 5, 64 KiB | 0.956 -> 0.960 | 0.882 -> 0.883 | 0.583 -> 0.584 |

Zen 5 1 KiB: 546 -> 692 MB/s (+27%). The M5's 16 and 64 KiB rows use the unchanged bulk
path: their movement is the host's noise. AES-128-GCM records are unchanged (same rows in
the receipts). What is left on Zen 5 at 1 KiB: the last chunk's Poly1305 (33 blocks, about
100 ns) runs alone after the last ChaCha20 call; at 16 KiB aws-lc's kernel is 6% ahead and
Blood's record path 13%.

**Checks** (b6c329c): `tests/run.sh` all passed on the Mac: 21 laws; 18 exports
`@noabort(strict)`; 32 declassifying functions (three new, of the kinds already listed:
ciphertext and plaintext bytes, the tag, the tag verdict), reviewed; vectors 113;
primitives 81,857 with and without hardware; engine 1,151 (-O2, ASan/UBSan, no-HW); fuzzing
30,000 + 3,000; wasm 3,000 of 3,000 in each module; interop 42 of 42; dist and lock current.
Zen 5: vectors, primitives (both builds), engine at -O2 and under ASan/UBSan with
LeakSanitizer, 300,000 fuzzing cases, and **interop 42 of 42** (`tests/interop.sh` in its
three shards: both suites, both groups, OpenSSL 4.1.1 and rustls, as client and server,
KeyUpdate, HelloRetryRequest, the three certificate kinds, the refusals, and the no-AES
build's ChaCha20 choice).

## Round 2: Blood, curve arithmetic, both suites

Receipts: `bench/results/round2-blood-chacha.txt` (both hosts, before and after, both
suites). Ratio: other's time / Clever's, above 1 Clever is faster. The M5 Max was on mains
power on a quiet-host script, but other agents kept its load average at 50 to 64, so its absolute
figures are low and only the paired ratios count; Zen 5 ran under a host lock at a
load of 2 to 4. M5 cells give pass 1 / pass 2.

**Handshakes** (AES-128-GCM suite; the ChaCha20 suite's are alike, in the receipts)

| | M5 rustls/Clever before | after | Zen 5 rustls/Clever before | after | Zen 5 Clever |
|---|---|---|---|---|---|
| X25519 | 1.158 / 1.187 | **1.280 / 1.231** | 0.723 | **0.775** | 168.4 -> 157.2 us |
| X25519MLKEM768 | 1.123 / 1.089 | **1.215 / 1.258** | 0.797 | **0.844** | 210.7 -> 199.5 us |

**Clever against Blood** (blood/Clever; Blood's `pkg/tls` has no X25519MLKEM768)

| workload | M5, AES | M5, ChaCha20 | Zen 5, AES | Zen 5, ChaCha20 |
|---|---|---|---|---|
| X25519 handshake | **1.148 / 1.179** | **1.156 / 1.174** | 0.875 | 0.867 |
| 64 B records | 0.687 / 0.723 | 0.867 / 0.814 | 0.831 | 0.904 |
| 1 KiB | 0.888 / 0.881 | 0.823 / 0.844 | 0.862 | 0.696 |
| 16 KiB | 0.907 / 0.905 | 0.928 / 0.973 | 0.992 | 0.866 |
| 64 KiB | 0.962 / 0.981 | 0.952 / 0.950 | **1.012** | 0.881 |
| 64 KiB, `tls13_seal` | **1.062 / 1.075** | 0.977 / 0.971 | **1.057** | 0.898 |

Clever leads Blood in handshakes on the M5 and trails it by 12 to 13% on Zen 5. On records
Blood is ahead at every size up to 64 KiB except 64 KiB through `tls13_seal` and, on Zen 5
with AES, 64 KiB and 16 KiB through `tls13_seal`; most at 64 B (Blood 1.4x on the M5); at 1 MiB Clever leads on both hosts
(1.09 to 1.15 with AES). A 64 B profile (M5) puts about 40% of Clever's samples in `memset`: the
compiler's stack erasure after each exported call that held secrets (two per record), which
Blood does not do. It stays (next ideas 2).

**ChaCha20-Poly1305 records against rustls** (now measured; before, two Clever engines
always agreed on AES): M5 64 B 0.97 / 0.94, 1 KiB 0.84 / 0.87, 16 KiB 1.05 / 1.04, 64 KiB
1.04 / 1.01; Zen 5 64 B 1.15, 1 KiB 0.68, 16 KiB 0.95, 64 KiB 0.96.

**Curve primitives against aws-lc** (`aws-lc/Clever`, paired in one process; the same
outputs over 200 seeds)

| | M5 before | after | Zen 5 before | after | Zen 5 Clever, us |
|---|---|---|---|---|---|
| X25519 public key (fixed base) | 0.606 | **0.764** | 0.460 | **0.554** | 10.30 -> 8.61 |
| Ed25519 sign | 0.624 | **0.762** | 0.480 | **0.568** | 22.07 -> 18.69 |
| Ed25519 verify | 1.068 | **1.124** | 0.804 | **0.897** | 30.46 -> 27.53 |
| X25519 (crypto's ladder) | 0.851 | 0.850 | 0.726 | 0.725 | 22.9 |

What changed: the fixed-base multiplication and Ed25519 verification moved from five 51-bit
limbs to four 64-bit limbs on crypto's x25519 row and reduction primitives (16 products a
multiplication instead of 25; `addDigit` 1,791 -> 1,206 instructions on the M5). The
algorithms stay: signed radix-16 comb with 32 x 8 Niels entries and 4 doublings; wNAF 5 for
A and wNAF 8 over 64 Niels multiples of B for verification. Tried and dropped: an X25519
ladder on 51-bit limbs (13% slower than crypto's on the M5), splitting the GCM bulk loop out
of short records (no smaller frame).

**Why Zen 5 handshakes are still behind.** The client and server of one handshake do two
fixed-base multiplications, two X25519 ladders, two verifications and one signature. On Zen 5
those cost 149 us in Clever before this round and 137 us now, against 102 us in aws-lc: the
35 us left is the whole gap to rustls (157.2 against 121.8 us). The asm says why: aws-lc's ladder and fixed base run two carry
chains at once with ADX (`adcx`/`adox`: 742 in the ladder loop) beside `mulx`. Clever's C
gives clang `__builtin_addcll` chains, which it lowers to one `adc` chain, the second chain's
carry saved by `setb`/`movzbl` (43 in one `addDigit`) and the next started with `add`. Same
`mulx` count, about 1.5x the instructions. On the M5 aws-lc's ladder puts half its products on
NEON; Clever's is scalar (175 `cset`s). Parity would take either ADX-aware lowering in the
compiler or a NEON/AVX-512 IFMA field, both outside this worktree.

**Harness**: `BENCH_SUITE=chacha` now runs records too: `tls13_server_suites` (new export,
between `tls13_server_new` and the first feed: 1 AES-128-GCM, 2 ChaCha20-Poly1305, 3 both)
restricts Clever's server, and every handshake is checked to have negotiated the suite.
`-DBENCH_BLOOD` (or `BLOOD_BIN`/`BLOOD_SRC` for `bench/run.sh`) links `bench/blood`, a
harness over Blood's public API, built from Blood's unmodified sources.

**Checks** (a26aa3c): `tests/run.sh` all passed on the Mac: 21 laws; 18 exports
`@noabort(strict)`; 29 declassifying functions, the reviewed list; vectors 113; primitives
81,857 with and without hardware; engine 1,151 (-O2, ASan/UBSan, `-DCLEVER_NO_HW`); fuzzing
30,000 + 3,000; wasm 3,000 of 3,000 in each module; **interop 42 of 42**; dist and lock
current. Zen 5: vectors 113, primitives 81,857 (both builds), engine 1,151 at -O2 and under
ASan/UBSan with LeakSanitizer (which found a leak in a new test, fixed in a26aa3c), 300,000
fuzzing cases under ASan/UBSan. Interop not run on Zen 5 then (it was in round 3: 42 of 42).

The brief assumed 0x1301 was missing. It was already negotiated, but every record redid
the AES key schedule and the GHASH powers, and copied its content twice; interop hardly
covered it. That is what changed.

## Apple M5 Max, before and after

Median of 9 rounds of 25 ms of thread CPU time, two passes of each binary in turn; both
engines under the same harness (`bench/results/native-aes-before-after.txt`). **The host was
not quiet**: on battery (12%) with a load average of 42, so the absolute figures are low.
The ratios are paired per round and agree between the passes; a run of `bench/run.sh` on a
quiet host, on mains power, is still owed. Ratio: other's time / Clever's; above 1 Clever is
faster. Each cell gives pass 1 / pass 2.

| workload | rustls/Clever before | after | OpenSSL/Clever before | after |
|---|---|---|---|---|
| X25519 handshake | 0.907 / 0.934 | **1.160 / 1.119** | 2.290 / 2.377 | 2.793 / 2.714 |
| X25519MLKEM768 handshake | 0.950 / 0.970 | **1.137 / 1.138** | 2.534 / 2.578 | 3.194 / 3.102 |
| 64 B records | 0.624 / 0.700 | **1.451 / 1.409** | 1.136 / 1.176 | 2.537 / 2.446 |
| 1 KiB | 0.850 / 0.864 | **1.215 / 1.309** | 0.987 / 1.034 | 1.539 / 1.512 |
| 16 KiB | 1.052 / 1.051 | **1.337 / 1.345** | 0.889 / 0.857 | 1.079 / 1.137 |
| 64 KiB | 0.927 / 0.965 | **1.173 / 1.211** | 0.877 / 0.859 | 1.082 / 1.096 |
| 1 MiB | 0.855 / 0.858 | **1.095 / 1.073** | 0.818 / 0.820 | 1.044 / 1.035 |
| 16 KiB, `tls13_seal` | | **1.428 / 1.456** | | 1.230 / 1.210 |
| 64 KiB, `tls13_seal` | | **1.301 / 1.277** | | 1.197 / 1.191 |

Clever's own handshake: 201.9 -> 160.9 us (X25519) and 252.7 -> 206.8 us (X25519MLKEM768)
in pass 1; 216.8 -> 181.0 and 255.1 -> 221.3 in pass 2. `/usr/bin/time -l`: peak footprint
3.5 MB before, 3.3 MB after.

## AMD EPYC 9B45 (Zen 5), before and after

7 rounds of 40 ms under a host lock, load average 5.6 to 8.1 on 8 CPUs. The "before"
harness still read the clock around Clever's calls (about 2% against it in handshakes).

| workload | Clever before | after | rustls/Clever before | after |
|---|---|---|---|---|
| X25519 handshake | 205.8 us | 168.6 us | 0.592 | **0.721 (loss)** |
| X25519MLKEM768 handshake | 338.6 us | 210.9 us | 0.692 | **0.796 (loss)** |
| 64 B records | 130 MB/s | 279 | 0.641 | 1.273 |
| 1 KiB | 1,213 | 1,626 | 0.568 | **0.778 (loss)** |
| 16 KiB | 2,336 | 2,519 | 0.343 | **0.374 (loss)** |
| 64 KiB | 2,320 | 2,497 | 0.347 | **0.373 (loss)** |

Bulk: aws-lc and OpenSSL use 256/512-bit VAES and VPCLMULQDQ there. Clever's intrinsics
(SPEC-v1 §8.2) are 128-bit only, so this needs a compiler change, outside this lane. The
kernel alone at 16 KiB: Clever seals at 5.6 GB/s and opens at 5.7, OpenSSL's EVP at 22.5
and 22.6 (on the M5 Max both do about 10 to 11).

## What changed, and what each step gave

Kernel figures are from a paired A/B (both versions in one process, alternating 0.4 ms
slices, M5 Max), which stays usable on a loaded host.

| change | effect |
|---|---|
| AES round keys and GHASH powers P_1..P_8 made once per traffic key | with the next two rows: 64 B 2.2x, 1 KiB 1.6x |
| content type joined inside the AEAD; records sealed from the caller's bytes and opened from the caller's input | fewer `memmove`s (536 -> 256 samples at 16 KiB) |
| `tls13_seal`, `tls13_sealed_size`: records straight into the caller's buffer | a further 3 to 9% at 16 and 64 KiB |
| HMAC, HKDF and signing hash on the SHA-2 instructions, still `Secret<..>` | with the hoisting: 136 -> 114 us (X25519, quick run) |
| content-type scan on vectors, 256 bytes a step, still constant time | 524 -> 253 ns at 16 KiB |
| safegcd in place of Fermat inversion | X25519 public key and Ed25519 signing -12%; verification -4% |
| fixed-base table scan as one masked pass | -1% |
| Ed25519 field multiply inlined | verification -13% |
| ML-KEM noise: two polynomials per two-state Keccak call | key generation, encapsulation, decapsulation -5 to -6% |

The ML-KEM decapsulation key is now erased once used; the GCM keys live in its place, so
the 3,072-byte key store other packages hard-code did not grow.

## Checks

`tests/run.sh`, all passed at 2ab5e63 (on the Mac without `--full`):
21 laws proven; 17 exports `@noabort(strict)`; declassification sites equal to the reviewed
list; RFC 8448 vectors 113; primitives against OpenSSL 81,857, with and without hardware;
engine against itself 846 (-O2, ASan/UBSan, `-DCLEVER_NO_HW`); fuzzing 30,000 cases native
and 3,000 in each wasm module; interop 42 of 42: both suites, both groups, OpenSSL and
rustls, as client and as server. On Zen 5 the vectors, primitives (both builds) and the
engine's 846 checks (-O2 and ASan/UBSan) pass, as do 300,000 fuzzing cases under ASan/UBSan
(`--full`'s three seeds). Interop has not been run on Zen 5.

The gate now runs its independent parts side by side: about 1.5 minutes.

## Where the time goes now (M5 Max, X25519MLKEM768 handshake)

Ed25519 double-scalar multiplication (the client's two verifications), then the X25519
ladder, then the fixed-base multiplications; ML-KEM and Keccak are each a few percent. At
1 KiB about 10% is `memset`: the compiler's 64 KiB stack scrub after each exported call
that held secrets. It is a security feature and stays.

## Next ideas

1. Compiler: 256/512-bit `aesEncRound` and `clmulLo/Hi`; the only way to close Zen 5 bulk.
2. Done in 0.4.2 (round 4). Left for the compiler: no stack mark in a function clang inlines.
3. Compiler: lower two-chain carry arithmetic to `adcx`/`adox` on x86-64 (BMI2 + ADX):
   the Zen 5 curve gap, about 35 us of each handshake (round 2).
4. A per-position fixed-base table (64 x 8 entries, 48 KiB) would drop the comb's 4
   doublings: about 6% of a fixed-base multiplication. Not done: small for its size.
5. Poly1305 two blocks at a time (h (r^2) + m r, two independent chains) for the part no
   ChaCha20 call can hide: the last chunk of every message (about 100 ns at 1 KiB on Zen 5).
