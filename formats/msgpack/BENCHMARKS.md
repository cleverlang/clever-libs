# Benchmarks

Apple M4, macOS arm64, CleverLang 0.4.2, Apple clang 21, rustc 1.90.0, rmp 0.8.15,
rmp-serde 1.3.1, msgpack (Python) 1.2.4 on Python 3.13.3, @msgpack/msgpack 3.1.3 on Node 22.15.0.
A laptop in use; load average 2 to 3.5 during the run. 7 repetitions, median and range.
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
- **Inlining differs.** The library is `out/dist/clever_msgpack.c` built with `clang -O3`, linked
  statically, no LTO: every `put*`, `next`, `skip` is an opaque call. rmp is compiled into the
  loop and inlined.

Times are per item (a scalar, str, bin or container header), except `reject`, which is per
message. **A ratio is ours / rmp: below 1 means the library is faster.**

## Caller-buffer codecs

| workload | items | bytes | encode: ours | encode: rmp | ratio | next: ours | rmp | ratio |
|---|---|---|---|---|---|---|---|---|
| small scalars | 4097 | 4099 | 2.57 (2.49-3.64) | 2.35 (2.32-2.37) | 1.09 | 2.08 (1.96-2.13) | 1.48 (1.38-1.71) | 1.41 |
| integers | 4097 | 25299 | 3.38 (3.22-3.47) | 4.34 (4.28-4.53) | 0.78 | 3.73 (3.69-5.71) | 4.55 (4.19-4.81) | 0.82 |
| floats | 4097 | 32731 | 2.53 (2.29-2.89) | 4.55 (4.44-4.71) | 0.56 | 3.61 (3.47-3.86) | 2.03 (1.89-2.47) | 1.78 |
| short strings | 4097 | 68336 | 11.81 (11.55-12.68) | 17.39 (16.42-18.29) | 0.68 | 1.95 (1.91-2.12) | 1.83 (1.80-1.94) | 1.06 |
| large strings (ascii) | 9 | 524329 | 1256.16 (1177.58-1276.54) | 1663.73 (1542.38-1693.02) | 0.76 | 8.01 (7.80-8.46) | 1.69 (1.67-1.82) | 4.75 |
| large strings (mixed) | 9 | 524329 | 5997.37 (5849.10-6003.32) | 56076.75 (52363.43-83899.52) | 0.11 | 8.40 (8.06-8.55) | 1.68 (1.62-2.03) | 4.99 |
| large binary | 9 | 524329 | 787.86 (707.47-810.53) | 792.97 (706.14-845.70) | 0.99 | 7.99 (7.83-8.37) | 1.76 (1.72-1.87) | 4.54 |
| wide array | 70001 | 209573 | 2.02 (2.02-2.10) | 3.04 (3.03-3.16) | 0.67 | 2.50 (2.40-2.79) | 1.51 (1.51-1.54) | 1.65 |
| nested maps | 4641 | 20998 | 6.44 (6.27-6.88) | 6.31 (6.19-6.50) | 1.02 | 2.16 (2.11-2.37) | 1.46 (1.33-1.50) | 1.48 |
| API payload | 1601 | 11283 | 7.95 (7.73-8.25) | 8.74 (8.30-9.06) | 0.91 | 2.27 (2.20-2.76) | 1.62 (1.61-1.73) | 1.41 |
| batch of messages | 16000 | 111178 | 7.93 (7.83-8.00) | 8.82 (8.53-8.97) | 0.90 | 2.40 (2.05-2.45) | 1.65 (1.64-1.69) | 1.45 |

| workload | get_*: ours | ratio | skip: ours | ratio | validate: ours | ratio | IgnoredAny |
|---|---|---|---|---|---|---|---|
| small scalars | - | - | 2.12 (2.10-2.17) | 0.70 | 2.11 (2.10-2.30) | 0.69 | 3.02 (2.94-3.36) |
| integers | - | - | 3.52 (3.48-3.61) | 0.50 | 3.49 (3.43-3.64) | 0.48 | 7.01 (6.35-7.41) |
| floats | - | - | 3.95 (3.82-4.15) | 0.67 | 3.95 (3.78-4.08) | 0.66 | 5.89 (5.71-5.93) |
| short strings | 4.80 (4.61-5.30) | 0.41 | 1.99 (1.99-2.02) | 0.17 | 4.49 (4.46-4.63) | 0.38 | 11.89 (11.72-12.65) |
| large strings (ascii) | 634.63 (633.80-646.20) | 0.60 | 7.75 (7.28-9.38) | 0.01 | 637.39 (636.12-645.33) | 0.61 | 1045.60 (1036.95-1105.14) |
| large strings (mixed) | 5343.66 (5329.26-5415.13) | 0.10 | 7.28 (6.44-8.07) | 0.00 | 5334.46 (5316.28-5446.46) | 0.11 | 55855.25 (52781.29-62895.33) |
| large binary | 8.10 (7.91-8.33) | 3.62 | 7.91 (6.71-8.15) | 2.23 | 7.90 (7.49-8.22) | 2.30 | 3.54 (3.43-3.59) |
| wide array | 2.29 (2.28-2.31) | 1.30 | 3.01 (3.01-3.04) | 0.80 | 3.02 (3.01-4.48) | 0.80 | 3.78 (3.76-3.79) |
| nested maps | 3.08 (3.07-3.14) | 0.94 | 2.58 (2.56-2.61) | 0.55 | 3.44 (3.44-3.45) | 0.73 | 4.70 (4.60-4.87) |
| API payload | 4.00 (3.97-4.09) | 0.86 | 2.44 (2.37-2.54) | 0.43 | 3.87 (3.85-4.00) | 0.68 | 5.66 (5.61-5.81) |
| batch of messages | 4.03 (3.97-4.09) | 0.83 | 2.95 (2.87-3.18) | 0.51 | 5.10 (5.03-5.16) | 0.88 | 5.79 (5.72-6.10) |
| rejecting: truncated payload | | | | | 2960.92 (2860.04-3056.33) | 0.70 | 4212.09 (4158.16-4261.27) |
| rejecting: 0xc1 in payload | | | | | 3036.19 (3012.58-3074.04) | 0.70 | 4361.96 (4292.22-4480.05) |

`get_*` is another API path, where a schema fixes each item's type, against rmp's typed reads by
the same schema; both check str UTF-8.

**Losses.** `next` takes about 1.4 to 1.8 times rmp's time on most workloads (under 1 ns an item)
and 4.5 to 5 times on large str and bin (about 6.5 ns an item against payloads of 64 KiB): an item
with a length field goes through the general path, and `next` is an opaque call writing four words
where rmp is inlined. `skip`, `validate` (2.2 and 2.3) and `get_bin` (3.6) lose on large binary for
the first reason. `get_uint` on the wide array takes 1.3 times rmp's time. Encoding small scalars
takes 1.09 times and nested maps 1.02: each `put*` is a call.

## Inlining `next`

`bench/lto.sh`: Homebrew LLVM and lld 23.1.8, rustc 1.90.0. clang's `target-features` and
`tune-cpu` attributes have to be removed from the IR, or nothing from the C is inlined into Rust.
Plain LTO inlines `put*` but **not `next`** (cost 2190 against a threshold of 225); "forced" marks
it `alwaysinline`. The C has another compiler here too. ns per item (ours / rmp):

| workload | next, LTO | next, LTO forced | get_*: LTO |
|---|---|---|---|
| small scalars | 2.10 (1.51) | 1.37 (0.65) | - |
| integers | 4.04 (0.94) | 2.89 (0.63) | - |
| floats | 4.25 (1.83) | 3.42 (1.16) | - |
| short strings | 1.62 (0.92) | 1.50 (0.85) | 3.22 (0.29) |
| large strings (ascii) | 6.71 (4.54) | 5.89 (3.28) | 547.98 (0.52) |
| large strings (mixed) | 6.93 (3.95) | 5.78 (3.35) | 5059.03 (0.10) |
| large binary | 6.63 (4.02) | 5.64 (3.25) | 6.23 (3.75) |
| wide array | 2.75 (1.82) | 2.11 (1.20) | 2.26 (1.49) |
| nested maps | 2.39 (1.79) | 1.78 (1.12) | 2.24 (0.65) |
| API payload | 2.42 (1.49) | 1.52 (0.93) | 2.71 (0.59) |
| batch of messages | 2.32 (1.42) | 1.52 (0.92) | 2.78 (0.58) |

## Python and JavaScript libraries

These build and serialize objects. That is other work than a codec over caller buffers does, so
**no speedup is claimed** from this table. Microseconds for a whole workload's buffer.

| workload | msgpack unpack | msgpack pack | @msgpack decode | @msgpack encode |
|---|---|---|---|---|
| API payload | 45.0 (44.8-48.7) | 24.5 (24.2-24.9) | 41.3 (41.2-46.8) | 46.4 (45.9-48.0) |
| batch of messages | 495.9 (492.9-499.9) | 428.6 (423.1-432.1) | 453.9 (450.0-462.7) | 688.4 (680.3-694.2) |
| floats | 54.5 (54.1-55.4) | 42.4 (39.9-47.9) | 33.5 (33.1-38.5) | 74.8 (73.8-75.9) |
| integers | 55.9 (54.6-57.3) | 47.7 (47.0-48.9) | 43.4 (43.0-44.3) | 65.3 (58.9-75.7) |
| large binary | 16.0 (15.5-16.5) | 15.2 (15.1-16.4) | 0.4 (0.4-0.4) | 28.6 (28.2-30.0) |
| large strings ascii | 31.6 (31.2-34.5) | 19.9 (19.8-20.1) | 27.7 (27.5-28.6) | 690.7 (562.1-702.4) |
| large strings mixed | 560.5 (552.8-582.7) | 14.8 (14.4-15.8) | 1335.4 (1301.0-1378.7) | 1319.9 (1299.4-1455.7) |
| nested maps | 151.8 (150.6-154.0) | 77.0 (76.2-82.5) | 465.8 (453.5-479.6) | 114.9 (111.9-120.4) |
| short strings | 191.6 (189.9-208.3) | 82.0 (81.0-83.4) | 263.1 (251.7-270.4) | 283.9 (280.0-296.2) |
| small scalars | 28.1 (27.6-28.7) | 36.7 (36.1-38.5) | 19.9 (19.5-22.3) | 37.1 (36.5-39.3) |
| wide array | 861.7 (845.1-916.6) | 693.7 (686.7-698.2) | 349.7 (343.3-379.2) | 1176.6 (1155.9-1182.9) |

## Cost of the FFI boundary

Nanoseconds per call: `put_uint` of mixed widths and `next` in C; one fixed value from Python
and wasm.

| boundary | put_uint | next |
|---|---|---|
| C, one translation unit | 1.66 (1.65-2.52) | 2.89 (2.63-3.01) |
| C, separate translation units | 2.19 (2.11-3.68) | 3.03 (2.79-3.55) |
| Python ctypes | 367 (354-379) | 447 (425-458) |
| wasm from Node | 12 (11-13) | 16 (16-17) |

From Python the ctypes call dominates everything the library does. A Python program that wants
speed should use `msgpack`.

## LLVM backend

`tools/ffi/ship.py` builds native libraries with `clever c --llvm`, not from the C. The same
harness on that object gains too: geometric mean of after/before against the first version 0.51
for `next`, 0.56 for `skip`, 0.64 for `validate`, 0.75 for `get_*`, 0.97 for encode.

## What optimization changed

Against the first complete version (commit c567301), same harness, alternated runs, the best of
9 per row. Geometric mean of after/before over the workloads, and the worst workload:

| operation | C build: mean | worst |
|---|---|---|
| encode (unchanged code) | 1.00 | 1.02 |
| next | 0.53 | 0.82 |
| get_* | 0.74 | 1.01 |
| skip | 0.59 | 0.75 |
| validate | 0.67 | 1.00 |
| reject | 0.73 | 0.74 |

In wasm on Node, `next` 0.53 and `skip` 0.35.

Kept: a packed marker table and fix-form paths; `next` split into short items and a general path,
so that the short items need no frame; 8-byte numbers loaded as one word; direct paths in
`get_uint`/`get_int` and, for short strings, in `get_str`. Earlier: an all-ASCII pass before the
UTF-8 validator. Each new path is tied to the general one by a `fast_*` law or by tests and
planted bugs.

| tried and dropped | why |
|---|---|
| splitting `item` by marker range; an ASCII probe inside the validator loop | no gain; mixed text 30 to 40% slower |
| inlining the general path's helpers | integers and API payload over 10% slower |
| a path for str, bin and containers with a length field | halved `next` on large items, but over 5% slower elsewhere |
| `storeLe64` for 8-byte writes | floats 12% faster, encode mean under 1% |
| `@cold` on the general path of `next` | large and mixed items over 10% slower; still not inlined under LTO |

Differences of a few percent are within this machine's noise: two identical binaries differ by up
to 3% in the best-of-9 figures and by up to 10% in medians.
