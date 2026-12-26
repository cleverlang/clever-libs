# Benchmarks

Apple M4, macOS arm64, CleverLang 0.4.2, Apple clang 21, rustc 1.90.0, rmp 0.8.15,
rmp-serde 1.3.1, msgpack (Python) 1.2.4 on Python 3.13.3, @msgpack/msgpack 3.1.3 on Node 22.15.0.
A laptop in use; load average 2 to 4.7 during the run. 7 repetitions, median and range.
Reproduce with `tests/run.sh` (installs the peers) then `bench/run.sh`.

## Method

- Inputs come from a fixed-seed generator. Before timing, both sides' encodings must be
  byte-identical and their decode checksums equal. Results are passed through `black_box`.
- **encode**: a `put*` loop against `rmp::encode` into the same preallocated buffer. For str both
  check UTF-8 (`put_str`; `std::str::from_utf8` then `write_str`).
- **decode**: a `next` loop against `rmp::decode` marker and typed reads, both folding kind,
  value and offset into one checksum.
- **skip**, **validate**: `skip` and `validate` against `rmp_serde` deserializing `IgnoredAny`.
  That is not the same work: it is recursive (depth limit 1024), checks str UTF-8 even where
  `skip` does not, hands invalid UTF-8 on as bytes instead of refusing it, and has no count
  limit. rmp has no non-recursive skip to compare with.
- **Inlining differs.** The library is `dist/clever_msgpack.c` built with `clang -O3`, linked
  statically, no LTO: every `put*`, `next`, `skip` is an opaque call. rmp is compiled into the
  loop and inlined.

Times are per item (a scalar, str, bin or container header), except `reject`, which is per
message. **A ratio is ours / rmp: below 1 means the library is faster.**

## Caller-buffer codecs

| workload | items | bytes | encode: ours | encode: rmp | ratio | decode: ours | decode: rmp | ratio |
|---|---|---|---|---|---|---|---|---|
| small scalars | 4097 | 4099 | 2.66 (2.60-2.81) | 2.32 (2.30-3.14) | 1.15 | 8.17 (7.92-8.96) | 1.96 (1.57-2.15) | 4.16 |
| integers | 4097 | 25299 | 3.29 (3.25-3.40) | 4.42 (4.32-4.52) | 0.75 | 6.92 (6.70-7.53) | 4.47 (4.28-4.52) | 1.55 |
| floats | 4097 | 32731 | 2.71 (2.37-2.84) | 4.47 (4.42-4.61) | 0.61 | 7.57 (6.25-7.83) | 2.72 (2.52-2.80) | 2.78 |
| short strings | 4097 | 68336 | 11.56 (11.03-13.25) | 16.65 (16.45-18.39) | 0.69 | 5.70 (4.53-6.03) | 1.76 (1.74-1.76) | 3.24 |
| large strings (ascii) | 9 | 524329 | 1201.07 (1116.57-1250.97) | 1657.22 (1599.14-1672.72) | 0.72 | 9.61 (9.33-10.62) | 1.71 (1.56-1.75) | 5.63 |
| large strings (mixed) | 9 | 524329 | 5934.18 (5834.42-6013.18) | 53366.32 (49953.85-55841.15) | 0.11 | 10.58 (9.27-10.62) | 1.67 (1.59-1.76) | 6.34 |
| large binary | 9 | 524329 | 789.36 (715.00-818.42) | 792.54 (709.36-794.99) | 1.00 | 9.89 (9.29-10.13) | 1.69 (1.60-1.75) | 5.87 |
| wide array | 70001 | 209573 | 2.27 (2.26-2.32) | 3.03 (3.02-3.10) | 0.75 | 4.93 (4.75-7.69) | 1.51 (1.51-1.54) | 3.27 |
| nested maps | 4641 | 20998 | 6.60 (6.52-6.81) | 6.32 (6.32-6.38) | 1.04 | 5.95 (4.38-6.58) | 1.34 (1.32-1.43) | 4.44 |
| API payload | 1601 | 11283 | 7.80 (7.68-8.10) | 8.60 (8.48-8.84) | 0.91 | 5.66 (4.99-6.47) | 1.61 (1.60-1.65) | 3.51 |
| batch of messages | 16000 | 111178 | 7.98 (7.77-8.13) | 8.71 (8.58-8.83) | 0.92 | 5.08 (4.74-5.60) | 1.63 (1.63-1.80) | 3.11 |

| workload | skip: ours | ratio | validate: ours | ratio | IgnoredAny |
|---|---|---|---|---|---|
| small scalars | 7.74 (7.52-8.12) | 2.37 | 7.75 (7.44-8.41) | 2.39 | 3.24 (3.13-3.33) |
| integers | 8.41 (8.32-8.69) | 1.27 | 8.30 (8.17-8.51) | 1.28 | 6.48 (6.41-6.63) |
| floats | 6.68 (6.56-7.00) | 1.12 | 6.70 (6.43-7.14) | 1.13 | 5.90 (5.87-6.08) |
| short strings | 2.99 (2.98-3.05) | 0.24 | 6.59 (5.84-7.42) | 0.54 | 12.19 (12.01-13.18) |
| large strings (ascii) | 10.66 (10.15-11.30) | 0.01 | 637.94 (636.03-640.21) | 0.61 | 1046.56 (997.30-1050.15) |
| large strings (mixed) | 10.95 (10.73-11.20) | 0.00 | 5338.60 (5332.91-5379.86) | 0.11 | 50609.19 (49243.35-64881.66) |
| large binary | 10.38 (10.16-10.59) | 2.39 | 10.43 (10.25-10.53) | 2.45 | 4.26 (4.06-4.38) |
| wide array | 4.49 (4.48-5.40) | 1.19 | 4.47 (4.24-4.57) | 1.19 | 3.77 (3.75-3.81) |
| nested maps | 4.24 (4.09-4.30) | 0.88 | 4.80 (4.71-4.87) | 0.99 | 4.87 (4.80-4.98) |
| API payload | 4.01 (3.94-4.04) | 0.66 | 5.46 (5.31-5.63) | 0.87 | 6.25 (6.12-6.52) |
| batch of messages | 4.49 (4.35-4.57) | 0.71 | 6.39 (6.22-6.56) | 1.00 | 6.37 (6.29-6.49) |
| rejecting: truncated payload | | | 4034.35 (4000.53-4191.04) | 0.86 | 4664.20 (4418.38-4718.53) |
| rejecting: 0xc1 in payload | | | 4145.03 (4001.36-4179.84) | 0.87 | 4740.83 (4523.32-4954.88) |

**Losses.** `next` is slower than rmp's inlined reads on every workload, by 1.5 to 6 times
(about 2.5 to 9 ns an item more; for large str and bin items it is under 11 ns against payloads of
64 KiB). `skip` and `validate` are slower on small scalars, integers, floats, wide arrays and
large binary. Encoding small scalars is 15% slower. Wins are largest where UTF-8 checking
dominates (mixed text) and where `IgnoredAny` recurses into nested data.

## Inlining `next`, and the typed getters

A later session than the tables above, so compare only within this section: medians of 3
alternated runs of medians of 7, load average 2.5 to 3.5. ns per item, with ours / rmp of the
same build in parentheses.

- **LTO** (`bench/lto.sh`; Homebrew LLVM and lld 23.1.8, rustc 1.90.0): clang's
  `target-features` and `tune-cpu` attributes have to be removed from the IR, or nothing from
  the C is inlined into Rust. Then `put*` are inlined, **but `next` is not**: `opt` reports it too
  large (cost 1075, threshold 225). "Forced" marks it `alwaysinline`. The C has another compiler
  here too, so not all of a difference is inlining.
- **get_***: another API path, where a schema fixes each item's type, against rmp's typed reads
  by the same schema; both check str UTF-8. Without LTO, then with it.

| workload | next, no LTO | next, LTO | next, LTO forced | get_*: no LTO, LTO |
|---|---|---|---|---|
| small scalars | 9.01 (5.89) | 6.61 (3.61) | 4.20 (2.44) | - |
| integers | 7.14 (1.54) | 6.72 (1.53) | 4.04 (0.88) | - |
| floats | 6.65 (2.61) | 7.74 (3.57) | 4.39 (1.56) | - |
| short strings | 3.59 (2.04) | 5.79 (3.29) | 1.50 (0.84) | 6.99 (0.62), 3.42 (0.30) |
| large strings (ascii) | 10.12 (5.99) | 8.84 (5.08) | 6.82 (3.79) | 641 (0.62), 545 (0.52) |
| large strings (mixed) | 9.94 (5.58) | 8.62 (4.90) | 6.71 (3.69) | 5347 (0.10), 5973 (0.11) |
| large binary | 10.04 (5.87) | 8.68 (4.93) | 6.89 (3.81) | 9.43 (5.72), 5.68 (3.40) |
| wide array | 7.46 (4.94) | 6.97 (4.59) | 2.66 (1.51) | 4.36 (2.48), 3.56 (2.34) |
| nested maps | 5.30 (3.76) | 6.11 (4.53) | 2.28 (1.51) | 4.79 (1.49), 3.03 (0.88) |
| API payload | 5.12 (3.18) | 5.84 (3.56) | 2.31 (1.38) | 5.93 (1.28), 3.15 (0.68) |
| batch of messages | 4.95 (3.00) | 5.74 (3.44) | 2.29 (1.35) | 5.82 (1.21), 3.18 (0.66) |

## Python and JavaScript libraries

These build and serialize objects. That is other work than a codec over caller buffers does, so
**no speedup is claimed** from this table. Microseconds for a whole workload's buffer.

| workload | msgpack unpack | msgpack pack | @msgpack decode | @msgpack encode |
|---|---|---|---|---|
| API payload | 44.4 (43.7-45.0) | 24.2 (23.7-24.8) | 41.1 (40.8-42.2) | 46.3 (44.7-46.5) |
| batch of messages | 485.4 (483.8-492.5) | 442.5 (439.1-452.8) | 453.5 (449.3-464.8) | 677.5 (670.4-716.4) |
| floats | 54.4 (54.1-57.3) | 41.2 (40.6-42.0) | 32.7 (32.4-33.1) | 63.7 (62.8-64.9) |
| integers | 55.7 (55.0-57.0) | 49.2 (47.1-53.1) | 45.1 (44.4-46.1) | 62.8 (58.0-68.3) |
| large binary | 15.7 (15.6-17.0) | 15.4 (15.3-15.9) | 0.4 (0.4-0.4) | 28.2 (28.0-31.4) |
| large strings ascii | 31.3 (31.2-31.5) | 19.8 (19.6-19.9) | 27.7 (27.5-31.3) | 566.5 (560.6-690.0) |
| large strings mixed | 552.2 (533.7-584.8) | 14.3 (14.3-14.6) | 1335.1 (1325.0-1377.9) | 1318.4 (1311.5-1335.5) |
| nested maps | 149.7 (146.9-153.1) | 75.0 (74.2-75.9) | 464.1 (453.6-473.7) | 104.0 (101.7-106.0) |
| short strings | 193.8 (190.9-196.0) | 85.3 (82.3-86.3) | 258.1 (256.2-265.0) | 285.6 (277.5-299.8) |
| small scalars | 27.6 (27.2-28.0) | 37.1 (34.9-39.0) | 19.4 (19.0-19.8) | 38.7 (36.2-41.7) |
| wide array | 859.4 (853.0-868.9) | 680.4 (666.7-712.3) | 348.6 (345.2-350.2) | 1033.6 (1022.0-1063.0) |

## Cost of the FFI boundary

Nanoseconds per call: `put_uint` of mixed widths and `next` in C; one fixed value from Python
and wasm.

| boundary | put_uint | next |
|---|---|---|
| C, one translation unit | 1.70 (1.69-2.93) | 5.45 (5.40-5.77) |
| C, separate translation units | 2.16 (2.12-3.40) | 5.20 (4.63-5.74) |
| Python ctypes | 351 (349-485) | 425 (419-429) |
| wasm from Node | 11 (11-13) | 55 (55-58) |

From Python the ctypes call dominates everything the library does. A Python program that wants
speed should use `msgpack`.

## LLVM backend

`tools/ffi/ship.py` builds native libraries with `clever c --llvm`, not from the C. The same
harness on that object (one run): decode within 25% of the C build in either direction, large
ASCII validation 554 ns per 64 KiB str against 638, no row changing from win to loss or back except
ties within 3%.

## What optimization changed

Measured before and after on the same harness (C build). Two changes, both keeping every law
and zero trap sites:

1. `item`: fast paths for the markers without a length field (the `fast_*` laws prove them equal
   to the general path). The chains of marker tests were the cost.
2. UTF-8: an all-ASCII pass 64 bytes a step before the validator.

| row | before ns/item | after ns/item |
|---|---|---|
| decode integers | 11.54 | 6.92 |
| decode small scalars | 10.03 | 8.17 |
| decode floats | 8.98 | 7.57 |
| decode API payload | 7.56 | 5.66 |
| skip short strings | 6.96 | 2.99 |
| skip API payload | 7.92 | 4.01 |
| skip batch of messages | 8.37 | 4.49 |
| validate short strings | 13.28 | 6.59 |
| encode large strings (ascii) | 2618 | 1201 |
| validate large strings (ascii) | 2398 | 638 |
| reject truncated payload | 6900 | 4034 |

Tried and dropped: splitting `item` by marker range (clang merged the copies again, no gain); a
probe for ASCII inside the validator's loop (made mixed text 30 to 40% slower in the C build).

A later round tried three decoder variants under a rule fixed beforehand: keep one only if the
geometric mean of the 11 `next` times falls by 15% and no decode workload gets more than 5%
slower. Geometric means of after/before, and the worst decode workload:

| variant | decode | worst | skip | validate |
|---|---|---|---|---|
| marker table packed into words | 0.97 | floats 1.21 | 0.89 | 0.92 |
| plus direct number, nil and bool paths | 0.89 | nested maps 1.35 | 0.73 | 0.78 |
| plus fix forms first, their bounds checks inline | 0.72 | integers 1.06 | 0.65 | 0.71 |

None was kept: the third misses the second condition, on integers alone (1.055 again in 10 more
alternated runs of that workload), so the codec is unchanged. Closing the gap therefore needs
both a cheaper `item` and an inlined `next`: ordinary LTO does not inline it, and even forced
it stays behind rmp on most workloads.
