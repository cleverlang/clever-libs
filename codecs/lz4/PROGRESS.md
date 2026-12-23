# lib-lz4 sprint progress

## Where it stands (Silesia-12; ratio = rival's time / Clever's, above 1 Clever is faster)

Against liblz4 1.11.1. Mac: cycles, as the host was overloaded (load 150-350). Zen 5: CPU time, x86-64-v3.

| workload | Mac before | Mac now | Zen 5 before | Zen 5 now |
|---|---|---|---|---|
| block decompress | 0.95 (147.9 Mc) | 0.99 (141.7 Mc) | 0.893 | 0.939 |
| frame decompress (4 MiB, checksum) | 0.97 (293.5 Mc) | **1.36** (209.8 Mc) | 0.92-0.95 | 1.02-1.10 |
| HC 3 (mr, ooffice, osdb, xml) | 0.90 (814.7 Mc) | 0.92 (802.2 Mc) | 0.985 | 1.039 |
| HC 9 (same four) | 0.94 (2336 Mc) | 0.95 (2296 Mc) | 1.044 | 1.060 |
| block compress | 0.98 (909 Mc) | unchanged | 0.91-0.97 | unchanged |
| frame compress (4 MiB, checksum) | 0.95 | not re-measured alone | 0.887 | 0.914 |

Instructions went up for decompression (block 571 -> 611 Mi, frame 663 -> 823 Mi) and down for HC 9
(8239 -> 7901 Mi). Ranges are separate runs; the last Zen 5 session was noisy (other agents).

Against Blood on Zen 5 (whole process, 5 iterations, user seconds, three rounds, noisy):

| workload | Blood | Clever before | Clever now |
|---|---|---|---|
| block decompress | 0.446-0.474 | 0.478-0.562 | 0.483-0.537 (**still behind**) |
| frame decompress | 0.598-0.626 | 0.623-0.717 | 0.577-0.657 (about level) |

Not measured: RSS, Blood on the Mac, HC 12.

## Wins landed

1. **XXH32 lanes kept scalar** (`xxhash32.clvr`). clang vectorized the stripe loop, which halves its speed on
   Apple cores (4.8 against 9.0 GB/s). Two 64-bit loads, split, stay scalar.
2. **8+8+8-byte match copy** for short matches (`block_dec.clvr`), not 16+16.
3. **4-byte tail filter in the HC searches** (`hc_enc.clvr`), where liblz4 compares 2. Same matches, fewer
   false candidates.

## Tried and rejected

| idea | result |
|---|---|
| length codes without branches in the decoder | 33% slower on both: decoding waits on the token-to-token chain, which predicted branches cut |
| one addition less in that chain (opaque 3) | Mac 5% fewer cycles, Zen 5 4.5% slower |
| progress proven by a countdown, not the saved position | Zen 5 4% slower |
| 32-byte vectors, separate short-literal path, nested short-sequence loop | level or slower |
| XXH32 inside the decode loop, one stripe a sequence | Mac 7-16% fewer cycles, Zen 5 about 10% slower (registers) |
| fast encoder: backward extension, short literals and match codes without branches | Zen 5 block compress 0.972 -> 0.942, nothing on the Mac; a noisy subset had shown +5% |

The Mac and Zen 5 want different decode loops; both Mac wins above are there to take if the package can ship
one loop per target.

## Bottlenecks left

- Fast encoder: about 35% of samples are the two "do 4 bytes match" branches, which byte-identical output fixes.
- Zen 5 block decode: `sao`, `ooffice`, `mozilla` (many literal runs of 15 or more).
- HC: the exit of the chain walk, about 22% of samples on `ooffice`.

## Gate

Every other check passes on the final sources: laws, `@noabort`, 0 trap sites on C and wasm, byte parity with
liblz4, 80,000 differential fuzz runs with 0 wrong verdicts, both wasm builds, `dist/`. The quick tier ran, not `--full`.

`tests/run.sh` ends in FAIL at its last check, `clever.lock`, **on the untouched commit too**: Clever 0.4.2 has another
hash than the compiler the lock was accepted with, and it reports the laws as `claimed`, not `proven`, although
`clever prove` proves them in the same run. The lock also lists `decFast` and `decodeBlock` as changed, from win 2, so it needs a
refresh in any case. Not accepted here: that would record a weaker trust surface.

## Baseline (Silesia-12, unmodified sources, Clever 0.4.2)

Sum over files of the best CPU time. Ratio = liblz4 1.11.1 time / Clever time (above 1: Clever faster).

Mac M5 Max (clang 23, -O3 -mcpu=native, 7 rounds; other agents were running):

| workload | liblz4 | Clever | ratio | Mi (liblz4 / Clever) | Mcycles (liblz4 / Clever) |
|---|---|---|---|---|---|
| block decompress | 43.81 ms | 46.30 ms | 0.946 | 526.8 / 570.6 | 137.4 / 146.1 |
| frame decompress | 94.43 ms | 98.91 ms | 0.955 | 623.8 / 662.9 | 285.1 / 293.3 |
| block compress | 287.62 ms | 300.46 ms | 0.957 | 2079.9 / 2614.7 | 887.3 / 909.2 |
| frame compress (4 MiB independent, checksum) | 327.93 ms | 343.32 ms | 0.955 | 2297.8 / 2952.9 | 1075.0 / 1125.6 |
| frame compress (64 KiB linked) | 281.56 ms | 307.98 ms | 0.914 | 2279.5 / 2973.0 | 912.9 / 976.4 |

Linux Zen 5 (clang 23, -O3 -march=x86-64-v3, 5 rounds; no hardware counters on this host):

| workload | liblz4 | Clever | ratio |
|---|---|---|---|
| block decompress | 39.13 ms | 43.93 ms | 0.891 |
| frame compress (4 MiB independent, checksum) | 292.86 ms | 312.76 ms | 0.936 |

## Findings

- Frame decompress costs about twice the cycles of block decompress (293 against 146 Mcycles);
  the difference is mostly the XXH32 content checksum.
- The compressor runs about 26% more instructions than liblz4 for about 2.5% more cycles.

## Harness

`codecs/lz4/bench/race/` holds copies of the scratch harness: `race.c` checks outputs, then times
several builds in turn; `r.sh MODE ROUNDS LIBS` runs it; `so.sh` and `lin.sh` build. The scripts expect
`race`, `ref.so`, `sil` (Silesia-12) and `dump` (liblz4's packed files) beside them. The working setup is
`/private/tmp/claude-501/s/284671737441/scratchpad/w` and, on clevergcp, `~/bvc/c2/lib-lz4`.
