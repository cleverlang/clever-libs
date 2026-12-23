# Lane 4: `formats/proto` against Blood `proto`, prost, Go and C++ protobuf

Branch `perf/beat-blood-proto`, 2026-12-23. Clever is fastest on every row of the Blood suite's `proto`
benchmark: 1.5x to 2.8x Blood, 2.0x to 3.7x prost, 3.5x to 5.3x Go, 2.0x to 3.3x C++ protobuf.
It already led every row before this work; the work took another 12% to 27% off its times.

## Final race (Zen 5)

ms per iteration, the least of 5 to 7 rounds; in brackets, how many times slower than Clever.
Same bytes and same checksum of every decoded field for all.

| row | Clever before | **Clever now** | Blood | prost | Go | C++ protobuf |
|---|---:|---:|---:|---:|---:|---:|
| decode, telemetry (13.0 MB) | 15.90 | **13.79** | 28.39 (2.06) | 47.15 (3.42) | 58.71 (4.26) | 28.34 (2.06) |
| decode, fresh memory each time | 16.64 | **14.57** | 28.85 (1.98) | 48.02 (3.30) | 60.10 (4.12) | 48.72 (3.34) |
| encode | 9.48 | **6.97** | 14.65 (2.10) | 15.90 (2.28) | 30.31 (4.35) | 14.62 (2.10) |
| encode, fresh buffer | 9.47 | **6.94** | 14.62 (2.11) | 16.02 (2.31) | 32.95 (4.75) | 14.76 (2.13) |
| roundtrip | 21.04 | **15.98** | 40.51 (2.54) | 58.48 (3.66) | 84.36 (5.28) | 37.55 (2.35) |
| decode, long strings (17.3 MB) | 9.29 | **7.92** | 22.38 (2.83) | 28.05 (3.54) | 31.72 (4.01) | 18.45 (2.33) |
| encode, long strings | 6.08 | **4.68** | 7.05 (1.51) | 9.32 (1.99) | 16.41 (3.51) | 11.77 (2.51) |

C++ `decode` is on an arena with a kept first block. With one message object reused: 27.49 ms
(1.99) and 15.64 ms on long strings (1.99).

About 5 ms of every decode row (3 ms on long strings) is the harness reading each field for the
checksum. The codec alone: 10.92 -> **8.76 ms** (1.48 GB/s), long strings 6.11 -> **4.92 ms** (3.52 GB/s).

**What the others do that Clever does not.** Blood, prost, Go and C++ build owned objects and copy
strings; Clever decodes to records in one arena, with strings as spans of the input. That is a
difference in interface, not only in code, and a good part of the decode ratios. Clever also checks
UTF-8 when encoding.

Set-up: AMD EPYC 9B45, one pinned core under the shared lock, everything x86-64-v3. Blood compiler
0.0.19 on `pkg/proto` of the local checkout (the suite pins 0.0.13), `--release --lto=thin`; prost
0.14.6, thin LTO; Go protobuf 1.36.12, GOAMD64=v3; C++ protobuf 36.2 from source, `clang -O3`.
Raw output: `formats/proto/bench/blood/results/2026-12-23-zen5.txt`; to run it: `formats/proto/bench/blood/`.

## What was gained, in order

Zen 5, ms. Each step was raced against the one before it; the first three rows time codec and
checksum together.

| change | effect |
|---|---|
| Strings: one 64-byte ASCII test for every length, no branch on it | decode 16.05 -> 14.65, encode 9.47 -> 8.45, long encode 6.14 -> 5.43 |
| Packed runs of at most 64 bytes: one mask gives count and ends, no counting pass | decode 16.03 -> 15.12, long decode 9.18 -> 8.44 |
| Tag and one-byte varint in one store | encode 8.47 -> 8.28 |
| Singular varint and string fields share two table-driven arms instead of a jump each | codec-only decode 9.25 -> 8.76 |
| Fields left out when zero are written without a branch | encode 8.45 -> 7.03, long encode 5.53 -> 4.77 |
| The ASCII test by lane compare instead of a 64-bit mask | encode 7.03 -> 6.77 |

The profile was flat; the time was in branches a predictor cannot guess (is the field there, how
long is it). The brief's reverse-pass encode was already in the package.

Tried and dropped: no 2-byte varint path (no change); 32- and 64-byte string copies in line
(encode 3% slower); **packed varints written without a branch: 4% faster on long strings here, but
40% slower on the package's order book**, which only the check below showed. Not tried: shuffle-table
(masked-vbyte) packed decode and `pext`.

## The package's own messages (Zen 5, old `dist/` against new)

Time now / before: telemetry decode 0.89 (500 B) and 0.97 (64 KB), encode 0.90 and 0.89; order book
decode 0.87 and 1.01, encode 1.02 and 0.99; address book decode 0.98 and 0.98, encode 0.99 and 1.01.
So these gain less than the Blood message, and the large order book and address book not at all.

## Not measured

- **No new Mac numbers.** The M5 Max was at a load of 70 to 300 all session. `formats/proto/BENCHMARKS.md`
  is still the November measurement of the old code, with its losses to C++ (`orderbook-64K` decode,
  1.09; small varint encode, up to 1.06); nothing here shows they are gone.
- upb and protobuf-c were not raced on Zen 5.

## Gate: `formats/proto/tests/run.sh --full` passes on this tree

| check | result |
|---|---|
| laws, by the kernel | 104 of 104 (5 new) |
| exports `@noabort(strict)`, `CLEVER_TV=strict` | 30 of 30 |
| trap sites; `unsafe` | 0 (C and wasm); 0 |
| vectors | 2,219 (597 new) |
| UTF-8 against RFC 3629 | 64,937,700 strings, 0 differ |
| differential: model, C++, upb, prost; ASan/UBSan; wasm | 60,000 cases, 0 failures |
| fuzzing, ASan/UBSan | 240,000 iterations, 0 failures |
| planted bugs | 49 of 49 caught (11 new) |

The first full run let 3 of the new planted bugs live: no vector put a fault in the new fast paths,
which need 64 bytes behind the field. The new vectors do. The codec did not change after that.

## Toolchain notes

- The `.clv` -> `.clvr` rename had broken `tools/protoc_clever.py` and the pinned compiler (79f63e4),
  so `dist/` could not be rebuilt. Both work again, and rebuilt the old `dist/` unchanged first.
- **With Clever 0.4.2 the four exports whose messages recurse** (decode and encode of `TestAll` and
  `LogBatch`) **fail `@noabort(strict)`**: it puts a stack check in recursive functions. This was so
  before this work. The proofs hold for the pinned compiler.
