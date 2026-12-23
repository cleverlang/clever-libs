# lib-lz4 sprint progress

Status: baseline and first findings only. **No optimization has landed; `src/` is unchanged.**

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

Linux frame decompress and block compress were cut off by the timeout. Not measured: HC, RSS, Blood on either host.

## Findings

- Frame decompress costs about twice the cycles of block decompress (293 against 146 Mcycles);
  the difference is mostly the XXH32 content checksum.
- The compressor runs about 26% more instructions than liblz4 for about 2.5% more cycles.

## Ideas, untested

1. Hash one 16-byte stripe per sequence inside the decode loop, lagging the output, so the
   checksum overlaps decoding. The same for the content checksum in frame compression.
2. XXH32 lanes in one `Vec<U32, 4>` (check which vector operations 0.4.2 offers).
3. Trim `decFast` (8% more instructions than liblz4) and the search loop's extra checks.

Compressed output must stay byte-identical to liblz4 (tests/c/bcheck.c, fcheck.c).

## Harness

`codecs/lz4/bench/race/` holds copies of the scratch harness: `race.c` checks outputs, then times
several builds in turn; `r.sh MODE ROUNDS LIBS` runs it; `so.sh` and `lin.sh` build. The scripts expect
`race`, `ref.so`, `sil` (Silesia-12) and `dump` (liblz4's packed files) beside them. The working setup is
`/private/tmp/claude-501/s/284671737441/scratchpad/w` and, on clevergcp, `~/bvc/c2/lib-lz4`.
