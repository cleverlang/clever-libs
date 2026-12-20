# Benchmarks

clever-json against simdjson 5.2.0, yyjson 0.12.0, serde_json 1.0.150 and sonic-rs 0.5.11,
on an Apple M5 Max (macOS 27.3). Every row is here: wins, ties and losses.

## Method

- **Builds.** Clever's C (`clever c --require-noabort`, the pinned compiler in
  `deps/clever/COMMIT`), simdjson's amalgamation and yyjson are built from source by the
  same clang with `-O3 -mcpu=native` and timed in one process (`bench/c/bench.cpp`).
  simdjson's runtime dispatch picks its `arm64` kernel. serde_json and sonic-rs are built
  with `cargo --release`, fat LTO, one codegen unit and `-C target-cpu=native`, timed in
  `bench/rust`. serde_json uses its default features. Its `float_roundtrip` feature is
  described in its Cargo.toml as "approximately 2x performance cost for parsing floats
  compared to the default best-effort precision". The differential tests use it; the
  timings don't.
- **Samples.** One sample is a fresh process that times about 40 ms of calls on one file,
  after checking that every call gives the same result. Each row runs 12 rounds. The order
  of the libraries rotates every round, the first round is discarded, and a library's time
  is its median over the other 11. Ratios are Clever's time over the other library's:
  below 1, Clever is faster. Within 5% counts as a tie. The host lock is held throughout,
  and the load average is recorded.
- **Buffers.** Clever's buffers, simdjson's parser and yyjson's pool allocator are
  allocated once, outside the timed loop. serde_json and sonic-rs allocate per call, as
  their APIs do.

## What is compared

| op | clever-json | simdjson | yyjson | serde_json | sonic-rs |
|---|---|---|---|---|---|
| parse | `clever_json_parse`: a tape with unescaped strings and parsed numbers | `dom::parser::parse` | `yyjson_read_opts` (immutable DOM) | `from_slice::<Value>` | `from_slice::<Value>` |
| validate | `clever_json_validate`: no tape | the DOM parse: simdjson has no validator that does less (On Demand validates only what is read) | `yyjson_read_opts` | `from_slice::<IgnoredAny>` (checks the whole text, builds nothing) | the same |
| minify | `clever_json_minify` | `simdjson::minify` (neither validates; identical output) | none | none | none |
| roundtrip | parse, then `clever_json_write` | DOM parse, then `simdjson::to_string` | `yyjson_read_opts`, then `yyjson_write_opts` | `from_slice::<Value>`, then `to_vec` | the same |

Validate is like for like only against serde_json's and sonic-rs's `IgnoredAny`: simdjson's
and yyjson's numbers here are full DOM parses. Roundtrip outputs: Clever's and yyjson's
are identical on every file here (the same digest).

## Summary

This is Round 5 (the code of the commit that adds these numbers). Round 5 set out to close
Round 4's remaining 7 to 13% native DOM parse gap to simdjson 5.2.0 while preserving zero
regressions on minify, validate, roundtrip, WebAssembly SIMD128, RFC 8259 conformance, and
`0` trap sites (`@noabort(strict)`). **Native DOM parse flipped from 0W/0T/6L in Round 4 to
1W/5T/0L against simdjson 5.2.0 (geomean 1.037x faster than simdjson; 0 parse losses),
flipped yyjson on parse from 2W/2T/2L to 4W/1T/1L, swept simdjson 6W/0T/0L on roundtrip
(0.80x to 0.91x), and lifted overall simdjson counts from 9W/6T/9L (10/4/10 re-timed) to
13W/8T/3L — while shrinking `_clever_json_parse` stack spills from 118 to 66 ops.**

- **Native parse (`bench/results/2026-11-25-round5.json`, load 7.7 to 5.9):**
  - Against simdjson 5.2.0: **1 faster / 5 tie / 0 slower** (0.75x to 1.04x; geomean
    0.964x time / **1.037x faster**; Round 4 re-timed was 0/0/6 at 1.06x to 1.13x).
    `gsoc-2018` jumped from 5.67 to **8.31 GB/s** (0.68x Round 4 time, **0.75x** simdjson),
    `citm_catalog` from 4.59 to **5.75 GB/s** (0.80x, 1.01x simdjson), `canada` from 1.70 to
    **1.95 GB/s** (0.87x, 0.99x simdjson), `twitterescaped` from 3.12 to **3.64 GB/s**
    (0.86x, 1.02x simdjson), `github_events` from 5.19 to **5.74 GB/s** (0.90x, 1.04x
    simdjson), and `twitter` from 4.78 to **4.81 GB/s** (1.02x simdjson; Round 4 re-timed
    was 1.11x).
  - Against yyjson 0.12.0: **4 faster / 1 tie / 1 slower** on parse (`gsoc-2018` **0.61x**,
    `github_events` **0.84x**, `citm_catalog` **0.89x**, `twitter` **0.93x**,
    `twitterescaped` 1.04x tie, `canada` 1.12x; Round 4 re-timed was 2/2/2).
  - Against serde_json 1.0.150: **17 faster / 1 tie / 0 slower** across parse, validate and
    roundtrip (`canada` validate 0.95x sits on the 5% tie boundary).
  - Against sonic-rs 0.5.11: **15 faster / 2 tie / 1 slower** (Round 4: 14/0/4; only
    `canada` roundtrip 1.08x remains slower).
- **Native roundtrip, validate & minify:** Roundtrip swept simdjson **6 faster / 0 tie / 0
  slower** (`0.80x` to `0.91x` across all six files; `gsoc-2018` flipped from 1.02x to
  **0.84x** and `canada` from 0.94x to **0.91x**). Validate is **4 faster / 1 tie / 1
  slower** against simdjson (`twitterescaped` flipped from 0.97x to **0.91x**; `citm_catalog`
  remains the lone validate loss at 1.07x) and **6 faster / 0 tie / 0 slower** against yyjson.
  Minify has zero regressions (`canada` **23.34 GB/s** **0.62x**, `twitterescaped` **23.17
  GB/s** **0.63x**; `twitter` 1.13x and `github_events` 1.06x remain the other two simdjson
  losses).
- **WebAssembly (`bench/results/2026-11-25-round5-wasm.txt`, `node --no-maglev` v26.13.1,
  load 10.4 to 9.2):** Round 5 SIMD128 improved parse on all three files (`twitter` **1.77
  GB/s**, **0.90x** pool-allocated emscripten yyjson and **1.70x** faster than V8
  `JSON.parse`; `canada` **0.98 GB/s**, **1.40x** V8 `JSON.parse`; `citm_catalog` **2.39
  GB/s**, **1.86x** V8 `JSON.parse`, narrowing the gap to yyjson from 1.90x to 1.53x).
  `citm_catalog` validate (`2.45` to `2.42`) and `canada` roundtrip (`0.45` to `0.44`) are
  essentially flat. Module sizes: `clever_json.simd.wasm` 81 KB (`0` `unreachable`),
  `clever_json.wasm` (`--direct`) 375 KB.
- **Counts, Round 5's run:** against simdjson **13 faster / 8 tie / 3 slower** (Round 4
  re-timed: 10 / 4 / 10; published: 9 / 6 / 9); against yyjson **11 / 1 / 6** (Round 4:
  7 / 4 / 7); against serde_json **17 / 1 / 0** (Round 4: 18 / 0 / 0); against sonic-rs
  **15 / 2 / 1** (Round 4 re-timed: 14 / 1 / 3).

## Native results

Run of 2026-11-25 05:44:27, load average 7.7 at the start and 5.9 at the end, simdjson's `arm64` kernel, 11 rounds per row, compiler 1e23a4d5 0fac8f23a1bfae03.

### parse

| file | bytes | Clever GB/s | simdjson GB/s | yyjson GB/s | serde_json GB/s | sonic-rs GB/s | vs simdjson | vs yyjson | vs serde_json | vs sonic-rs |
|---|---|---|---|---|---|---|---|---|---|---|
| `twitter` | 631,515 | 4.81 | 4.91 | 4.47 | 0.60 | 2.84 | 1.02 | **0.93** | **0.12** | **0.59** |
| `citm_catalog` | 1,727,204 | 5.75 | 5.80 | 5.10 | 0.99 | 3.66 | 1.01 | **0.89** | **0.17** | **0.64** |
| `canada` | 2,251,051 | 1.95 | 1.93 | 2.20 | 0.64 | 1.99 | 0.99 | 1.12 | **0.33** | 1.02 |
| `gsoc-2018` | 3,327,831 | 8.31 | 6.21 | 5.07 | 1.83 | 6.96 | **0.75** | **0.61** | **0.22** | **0.84** |
| `github_events` | 65,132 | 5.74 | 5.97 | 4.85 | 0.86 | 3.60 | 1.04 | **0.84** | **0.15** | **0.63** |
| `twitterescaped` | 562,408 | 3.64 | 3.71 | 3.81 | 0.55 | 2.75 | 1.02 | 1.04 | **0.15** | **0.75** |

### validate

| file | bytes | Clever GB/s | simdjson GB/s | yyjson GB/s | serde_json GB/s | sonic-rs GB/s | vs simdjson | vs yyjson | vs serde_json | vs sonic-rs |
|---|---|---|---|---|---|---|---|---|---|---|
| `twitter` | 631,515 | 4.96 | 4.97 | 4.57 | 2.31 | 2.05 | 1.00 | **0.92** | **0.47** | **0.41** |
| `citm_catalog` | 1,727,204 | 5.35 | 5.74 | 5.05 | 2.39 | 2.78 | 1.07 | **0.94** | **0.45** | **0.52** |
| `canada` | 2,251,051 | 2.32 | 1.91 | 2.18 | 2.21 | 2.04 | **0.83** | **0.94** | 0.95 | **0.88** |
| `gsoc-2018` | 3,327,831 | 8.49 | 6.27 | 5.11 | 5.16 | 4.87 | **0.74** | **0.60** | **0.61** | **0.57** |
| `github_events` | 65,132 | 6.67 | 5.79 | 4.74 | 2.58 | 2.23 | **0.87** | **0.71** | **0.39** | **0.33** |
| `twitterescaped` | 562,408 | 3.67 | 3.33 | 3.46 | 1.91 | 1.09 | **0.91** | **0.94** | **0.52** | **0.30** |

### minify

| file | bytes | Clever GB/s | simdjson GB/s | vs simdjson |
|---|---|---|---|---|
| `twitter` | 631,515 | 12.61 | 14.27 | 1.13 |
| `citm_catalog` | 1,727,204 | 15.00 | 15.25 | 1.02 |
| `canada` | 2,251,051 | 23.34 | 14.58 | **0.62** |
| `gsoc-2018` | 3,327,831 | 15.69 | 15.22 | 0.97 |
| `github_events` | 65,132 | 14.27 | 15.07 | 1.06 |
| `twitterescaped` | 562,408 | 23.17 | 14.60 | **0.63** |

### roundtrip

| file | bytes | Clever GB/s | simdjson GB/s | yyjson GB/s | serde_json GB/s | sonic-rs GB/s | vs simdjson | vs yyjson | vs serde_json | vs sonic-rs |
|---|---|---|---|---|---|---|---|---|---|---|
| `twitter` | 631,515 | 2.67 | 2.14 | 3.00 | 0.48 | 1.70 | **0.80** | 1.12 | **0.18** | **0.64** |
| `citm_catalog` | 1,727,204 | 3.39 | 2.82 | 4.00 | 0.85 | 2.31 | **0.83** | 1.18 | **0.25** | **0.68** |
| `canada` | 2,251,051 | 0.81 | 0.74 | 1.03 | 0.46 | 0.87 | **0.91** | 1.28 | **0.57** | 1.08 |
| `gsoc-2018` | 3,327,831 | 4.01 | 3.38 | 2.94 | 1.10 | 3.95 | **0.84** | **0.73** | **0.27** | 0.99 |
| `github_events` | 65,132 | 2.89 | 2.37 | 3.24 | 0.62 | 2.06 | **0.82** | 1.12 | **0.22** | **0.71** |
| `twitterescaped` | 562,408 | 2.21 | 1.79 | 2.34 | 0.44 | 1.62 | **0.81** | 1.06 | **0.20** | **0.73** |

Clever's time over the other library's; **bold**: Clever faster by more than 5%; within 5%: a tie.

| against | Clever faster | tie | Clever slower |
|---|---|---|---|
| simdjson | 13 | 8 | 3 |
| yyjson | 11 | 1 | 6 |
| serde_json | 17 | 1 | 0 |
| sonic-rs | 15 | 2 | 1 |

The raw samples are in `bench/results/2026-11-25-round5.json`. Round 4's own run is in
`bench/results/2026-11-24-round4.json`, Round 3's in `2026-11-24-round3.json`, Round 2's in
`2026-11-23-round2.json`, and Round 1's in `2026-11-23-final.json`.

## Round 4 to Round 5

Round 4 is commit `749abf3`. Its package (`out/r4json`) was built by the same compiler into
the same `bench/c/bench.cpp` (`PKG=out/r4json OUT=out/bench-r4 tools/build_bench.sh`) and
timed by `bench/run.py --rounds 11 --cbench out/bench-r4/bench` immediately before Round 5's
run under `tools/heavy.sh`. Raw samples: `bench/results/2026-11-25-round4-retimed.json` and
`bench/results/2026-11-25-round5.json`; `bench/compare.py ... 4 5` produces the table.

Round 4 (`749abf3 (Round 4)`) and Round 5 (`Round 5`), timed one after the other: load average 6.1 to 7.7 and 7.7 to 5.9.

| file | op | Round 4 GB/s | Round 5 GB/s | R5 / R4 time | vs simdjson R4 | vs simdjson R5 | vs yyjson R4 | vs yyjson R5 |
|---|---|---|---|---|---|---|---|---|
| `twitter` | parse | 4.78 | 4.81 | 0.99 | 1.11 | 1.02 | 1.00 | 0.93 |
| `citm_catalog` | parse | 4.59 | 5.75 | **0.80** | 1.11 | 1.01 | 0.99 | 0.89 |
| `canada` | parse | 1.70 | 1.95 | **0.87** | 1.07 | 0.99 | 1.22 | 1.12 |
| `gsoc-2018` | parse | 5.67 | 8.31 | **0.68** | 1.06 | 0.75 | 0.90 | 0.61 |
| `github_events` | parse | 5.19 | 5.74 | **0.90** | 1.13 | 1.04 | 0.93 | 0.84 |
| `twitterescaped` | parse | 3.12 | 3.64 | **0.86** | 1.12 | 1.02 | 1.15 | 1.04 |
| `twitter` | validate | 4.95 | 4.96 | 1.00 | 1.02 | 1.00 | 0.92 | 0.92 |
| `citm_catalog` | validate | 4.70 | 5.35 | **0.88** | 1.07 | 1.07 | 0.97 | 0.94 |
| `canada` | validate | 2.21 | 2.32 | 0.95 | 0.79 | 0.83 | 0.91 | 0.94 |
| `gsoc-2018` | validate | 6.64 | 8.49 | **0.78** | 0.81 | 0.74 | 0.66 | 0.60 |
| `github_events` | validate | 6.26 | 6.67 | **0.94** | 0.90 | 0.87 | 0.74 | 0.71 |
| `twitterescaped` | validate | 3.51 | 3.67 | 0.95 | 0.97 | 0.91 | 1.02 | 0.94 |
| `twitter` | minify | 12.59 | 12.61 | 1.00 | 1.14 | 1.13 |  |  |
| `citm_catalog` | minify | 14.94 | 15.00 | 1.00 | 1.02 | 1.02 |  |  |
| `canada` | minify | 20.71 | 23.34 | **0.89** | 0.66 | 0.62 |  |  |
| `gsoc-2018` | minify | 12.62 | 15.69 | **0.80** | 1.07 | 0.97 |  |  |
| `github_events` | minify | 13.97 | 14.27 | 0.98 | 1.06 | 1.06 |  |  |
| `twitterescaped` | minify | 21.93 | 23.17 | **0.95** | 0.66 | 0.63 |  |  |
| `twitter` | roundtrip | 2.58 | 2.67 | 0.97 | 0.81 | 0.80 | 1.16 | 1.12 |
| `citm_catalog` | roundtrip | 2.96 | 3.39 | **0.87** | 0.87 | 0.83 | 1.22 | 1.18 |
| `canada` | roundtrip | 0.71 | 0.81 | **0.88** | 0.94 | 0.91 | 1.33 | 1.28 |
| `gsoc-2018` | roundtrip | 3.12 | 4.01 | **0.78** | 1.02 | 0.84 | 0.90 | 0.73 |
| `github_events` | roundtrip | 2.88 | 2.89 | 1.00 | 0.83 | 0.82 | 1.14 | 1.12 |
| `twitterescaped` | roundtrip | 1.98 | 2.21 | **0.90** | 0.85 | 0.81 | 1.11 | 1.06 |

| against | Round 4 faster / tie / slower | Round 5 faster / tie / slower |
|---|---|---|
| simdjson | 10 / 4 / 10 | 13 / 8 / 3 |
| yyjson | 7 / 4 / 7 | 11 / 1 / 6 |
| serde_json | 18 / 0 / 0 | 17 / 1 / 0 |
| sonic-rs | 14 / 1 / 3 | 15 / 2 / 1 |

What changed in Round 5:

- **Stage 1 all-inside-string 64B fast path & 5-entry EOF sentinel (`json/stage1.clvr`,
  `wasm/stage1.clvr`).** When a 64-byte block starts inside a string and contains no quotes
  (`(inside & ~quoteRaw) == NO_RESULT`) and does not end on a backslash, `stage1` skips
  `bs`, `escapes`, `prefixXor`, operator classification and the 64-bit `v.lt(32)` mask,
  running only `minLane(v) < 32`, `utf8Block` and `flatten(prevStarts)` — lifting
  `gsoc-2018` parse from 5.67 to **8.31 GB/s** (`0.75x` simdjson). Guarding `n > room`
  inside `prevStarts != 0` avoids reloading `room` on empty blocks; a 5-entry EOF sentinel
  (`idx[n..n+4] = inp.len.truncU32()`) lets stage 2 read ahead safely without per-token
  bounds checks.
- **5-op NEON `minLane(v ^ splat(BACKSLASH)) != 0` key & string fast paths (`json/tape.clvr`).**
  For object keys (`klen = q2 -% q -% 2 <= 31`) and string values (`slen = pNext -% p -% 2`),
  checking `buf[end] == QUOTE` plus `minLane(v ^ BACKSLASH) != 0` replaces the 20-instruction
  64-lane `concat`/`laneMask`/`rbit`/`clz` sequence with 5 NEON ops (`eor`, `eor`, `umin`,
  `uminv`, `fmov`) for short keys/strings and 8 ops per 32 bytes for long strings.
- **Stage 2 register-pressure & scope compaction (`json/tape.clvr`).** Packed
  `(isObj << 63) | (cnt << 32) | open` into one `U64` `scope` word (`tbz`/`tbnz` on bit 63,
  1-word stack), replaced the spilled `step` counter with `while (i < n) decreases (n - i)`
  using the EOF sentinel, peeled the 1st close before the multi-close loop, and unified the
  tape room check once per iteration — dropping `_clever_json_parse` stack ops from 118 to 66.
- **Numeric array fast loop & number parser tuning (`json/tape.clvr`, `json/number.clvr`).**
  Added `parseNumericTree` for nested/flat numeric arrays (`canada`, `citm_catalog`),
  inline `fastInt64` + out-of-line `parseNumFallback`, an 8+1-digit integer shortcut for
  9-digit IDs, parallel `w * 10^15 + (d12 * 1000 + tail3)` fraction accumulation, and
  `eiselLemireK` (taking biased exponent `k = 342 + exp - fd` directly, eliminating
  `BIAS10` materialization and range checks from every float).

## Round 3 to Round 4

Round 3 is commit `05c3c63`. Its package (`out/r3pkg`) was built by the same compiler into
the same updated `bench/c/bench.cpp` (`PKG=out/r3pkg OUT=out/bench-r3 tools/build_bench.sh`)
and timed by `bench/run.py --rounds 11 --cbench out/bench-r3/bench` immediately before
Round 4's run. Raw samples: `bench/results/2026-11-24-round3-retimed.json` and
`bench/results/2026-11-24-round4.json`; `bench/compare.py ... 3 4` produces the table.

Round 3 (`05c3c63 (Round 3)`) and Round 4 (`Round 4`), timed one after the other: load average 5.6 to 5.9 and 5.9 to 6.0.

| file | op | Round 3 GB/s | Round 4 GB/s | R4 / R3 time | vs simdjson R3 | vs simdjson R4 | vs yyjson R3 | vs yyjson R4 |
|---|---|---|---|---|---|---|---|---|
| `twitter` | parse | 3.52 | 4.80 | **0.73** | 1.27 | 1.10 | 1.12 | 1.01 |
| `citm_catalog` | parse | 4.59 | 4.65 | 0.99 | 1.27 | 1.13 | 1.11 | 0.99 |
| `canada` | parse | 1.45 | 1.79 | **0.81** | 1.33 | 1.07 | 1.51 | 1.21 |
| `gsoc-2018` | parse | 4.49 | 5.73 | **0.78** | 1.08 | 1.09 | 0.80 | 0.89 |
| `github_events` | parse | 4.61 | 5.32 | **0.87** | 1.28 | 1.11 | 1.07 | 0.93 |
| `twitterescaped` | parse | 2.67 | 3.40 | **0.79** | 1.38 | 1.08 | 1.45 | 1.14 |
| `twitter` | validate | 4.61 | 5.21 | **0.88** | 0.99 | 1.01 | 0.92 | 0.93 |
| `citm_catalog` | validate | 6.02 | 5.05 | 1.19 | 0.97 | 1.08 | 0.85 | 0.95 |
| `canada` | validate | 2.32 | 2.36 | 0.98 | 0.83 | 0.82 | 0.95 | 0.92 |
| `gsoc-2018` | validate | 6.96 | 8.22 | **0.85** | 0.74 | 0.76 | 0.62 | 0.62 |
| `github_events` | validate | 5.81 | 6.51 | **0.89** | 1.02 | 0.91 | 0.85 | 0.76 |
| `twitterescaped` | validate | 3.51 | 3.76 | **0.93** | 1.05 | 0.98 | 1.10 | 1.03 |
| `twitter` | minify | 12.89 | 10.01 | 1.29 | 1.05 | 1.14 |  |  |
| `citm_catalog` | minify | 14.69 | 14.28 | 1.03 | 1.05 | 1.01 |  |  |
| `canada` | minify | 23.18 | 23.14 | 1.00 | 0.63 | 0.63 |  |  |
| `gsoc-2018` | minify | 16.38 | 15.67 | 1.05 | 0.82 | 0.97 |  |  |
| `github_events` | minify | 15.61 | 14.65 | 1.07 | 0.99 | 1.06 |  |  |
| `twitterescaped` | minify | 23.15 | 23.20 | 1.00 | 0.63 | 0.63 |  |  |
| `twitter` | roundtrip | 2.15 | 2.28 | **0.94** | 0.90 | 0.83 | 1.28 | 1.14 |
| `citm_catalog` | roundtrip | 3.05 | 3.24 | **0.94** | 0.92 | 0.86 | 1.30 | 1.23 |
| `canada` | roundtrip | 0.70 | 0.77 | **0.90** | 1.06 | 0.96 | 1.47 | 1.33 |
| `gsoc-2018` | roundtrip | 2.89 | 3.24 | **0.89** | 0.97 | 1.04 | 0.87 | 0.90 |
| `github_events` | roundtrip | 2.60 | 2.91 | **0.89** | 0.94 | 0.83 | 1.26 | 1.14 |
| `twitterescaped` | roundtrip | 1.79 | 2.13 | **0.84** | 1.01 | 0.85 | 1.33 | 1.12 |

| against | Round 3 faster / tie / slower | Round 4 faster / tie / slower |
|---|---|---|
| simdjson | 8 / 8 / 8 | 9 / 6 / 9 |
| yyjson | 7 / 0 / 11 | 7 / 4 / 7 |
| serde_json | 17 / 1 / 0 | 18 / 0 / 0 |
| sonic-rs | 13 / 1 / 4 | 14 / 0 / 4 |

What changed in Round 4:

- **Function outlining (fixing Round 2/3's register-pressure wall without `noinline`).**
  `stage1`, `copyStringEscape`, `flattenTail` and `numberSlow` (with `inline fun exactDouble`)
  are shared across callers so clang keeps all four out of line, shrinking
  `_clever_json_parse` from 3,006 to 1,297 instructions and giving stage 1 and stage 2
  separate register allocations.
- **Stage 1 (`json/stage1.clvr`, `wasm/stage1.clvr`).** Top-level `if (!checkEscapes)` split
  so `parse` runs a clean 64-byte pipelined loop (`scanBlockParse` + `utf8Block` overlapped
  with `flatten(prevStarts)`) with zero escape-check branches or live `bad`/`high` state;
  branchless `escapes` (matching simdjson's arm64 kernel); simdjson's `(v +% 3) >> 4`
  operator lookup (4 fewer NEON instructions per block); `if (inside != 0)` guard around
  `v.lt(32)`; stepped `4 + 4 + 4` `flatten` with out-of-line `flattenTail`.
- **Stage 2 strings (`json/strings.clvr`).** Peeled 32-byte unescaped fast path using a
  single 64-lane `laneMask(concat(bs, quote))` + `((bs - 1) & q) != 0` (proven by `bv` law
  `bs_quote_first`); inline 32-byte unescaped continuation loop for `>= 32`-byte value
  strings (eliminating call/spill overhead on URLs in `github_events`, `twitter` and
  `gsoc-2018`); out-of-line `copyStringEscape` with 4 pre-shifted `U32` hex tables
  (`HEX_S12..HEX_S0`, proven by `decide` law `hex_shift_tables`), 3-byte BMP `storeLe32`
  fast path, unlimited `\u` run loop, and instant closing-quote exit after `\u` runs.
- **Stage 2 numbers (`json/number.clvr`).** 64-byte slice-view `fastNumber64` (zero per-byte
  end checks, zero `min(c, len - p)` clamps, zero `POW10` table loads); parallel 8-digit
  (`eightDigits`) + 4-digit (`fourDigits`, `not_digits32_swar` proven by `bv`) + 2/3-digit
  tail fraction tree cutting the `canada.json` multiply chain from 15 to ~6 cycles; single
  shared `eiselLemire` call and out-of-line `numberSlow`.
- **Stage 2 tape loop (`json/tape.clvr`).** Single `buf` + `len` parameter (dropping the
  duplicate `inp` slice), unified `tapeRoom = tape.len - 4`, packed `kd = (d2 << 8) | kind`
  in one register, and single-load comma/close transitions.

## Round 2 to Round 3

Round 2 is commit cd9b856. Its package (`out/r2pkg`, a copy of its json/) was built by the
same compiler into the same bench (`PKG=out/r2pkg OUT=out/bench-r2 tools/build_bench.sh`)
and timed by `bench/run.py --cbench out/bench-r2/bench` just before Round 3's run. The raw
samples are in `bench/results/2026-11-24-round2-retimed.json` and
`bench/results/2026-11-24-round3.json`; `bench/compare.py ... 2 3` makes the table. Under
this load the R3 / R2 column is mostly noise. The per-run ratios to simdjson and yyjson
are the fairer comparison, and the A/B table after it is the measurement of the changes.

Round 2 (`cd9b856 (Round 2)`) and Round 3 (`Round 3`), timed one after the other: load average 8.5 to 11.7 and 11.7 to 8.6.

| file | op | Round 2 GB/s | Round 3 GB/s | R3 / R2 time | vs simdjson R2 | vs simdjson R3 | vs yyjson R2 | vs yyjson R3 |
|---|---|---|---|---|---|---|---|---|
| `twitter` | parse | 3.54 | 3.73 | **0.95** | 1.24 | 1.29 | 1.19 | 1.18 |
| `citm_catalog` | parse | 4.29 | 4.51 | 0.95 | 1.24 | 1.18 | 1.10 | 1.05 |
| `canada` | parse | 0.67 | 1.32 | **0.51** | 1.40 | 1.33 | 1.72 | 1.52 |
| `gsoc-2018` | parse | 4.83 | 5.10 | **0.95** | 1.11 | 1.11 | 0.95 | 0.92 |
| `github_events` | parse | 4.10 | 4.35 | **0.94** | 1.30 | 1.28 | 1.10 | 1.09 |
| `twitterescaped` | parse | 2.39 | 2.26 | 1.06 | 1.37 | 1.37 | 1.46 | 1.46 |
| `twitter` | validate | 4.76 | 4.94 | 0.96 | 0.98 | 0.99 | 0.91 | 0.92 |
| `citm_catalog` | validate | 5.50 | 5.45 | 1.01 | 0.96 | 0.99 | 0.86 | 0.86 |
| `canada` | validate | 1.25 | 2.13 | **0.59** | 0.77 | 0.83 | 1.01 | 0.94 |
| `gsoc-2018` | validate | 7.30 | 7.34 | 0.99 | 0.75 | 0.79 | 0.63 | 0.64 |
| `github_events` | validate | 5.39 | 5.51 | 0.98 | 1.00 | 1.01 | 0.84 | 0.85 |
| `twitterescaped` | validate | 3.19 | 2.96 | 1.08 | 1.01 | 1.05 | 1.08 | 1.11 |
| `twitter` | minify | 13.03 | 13.69 | 0.95 | 1.05 | 1.03 |  |  |
| `citm_catalog` | minify | 13.08 | 13.37 | 0.98 | 1.05 | 1.04 |  |  |
| `canada` | minify | 13.87 | 20.72 | **0.67** | 0.68 | 0.65 |  |  |
| `gsoc-2018` | minify | 16.03 | 16.95 | **0.95** | 0.85 | 0.81 |  |  |
| `github_events` | minify | 13.88 | 14.57 | 0.95 | 1.00 | 0.97 |  |  |
| `twitterescaped` | minify | 19.07 | 17.21 | 1.11 | 0.68 | 0.63 |  |  |
| `twitter` | roundtrip | 2.25 | 2.32 | 0.97 | 0.89 | 0.89 | 1.25 | 1.25 |
| `citm_catalog` | roundtrip | 2.61 | 2.85 | **0.92** | 0.94 | 0.89 | 1.29 | 1.26 |
| `canada` | roundtrip | 0.62 | 0.65 | 0.96 | 0.96 | 1.05 | 1.38 | 1.47 |
| `gsoc-2018` | roundtrip | 2.89 | 3.06 | **0.94** | 1.05 | 1.03 | 0.88 | 0.87 |
| `github_events` | roundtrip | 2.40 | 2.33 | 1.03 | 0.90 | 0.93 | 1.20 | 1.22 |
| `twitterescaped` | roundtrip | 1.63 | 1.44 | 1.14 | 0.94 | 0.97 | 1.28 | 1.24 |

| against | Round 2 faster / tie / slower | Round 3 faster / tie / slower |
|---|---|---|
| simdjson | 9 / 9 / 6 | 8 / 9 / 7 |
| yyjson | 6 / 1 / 11 | 7 / 0 / 11 |
| serde_json | 17 / 0 / 1 | 17 / 1 / 0 |
| sonic-rs | 12 / 1 / 5 | 13 / 1 / 4 |

What changed in the native code, measured by alternating builds of the package (min of 9
rounds per file, each build's time over Round 2's; `abn.sh`-style runs of `bench time
clever parse`, the four builds and simdjson and yyjson in rotation, load average 8 to 15):

| change | twitter | citm | canada | gsoc | github_events | twitterescaped | kept |
|---|---|---|---|---|---|---|---|
| the scope's count and tape index in one word (`scope`: count << 32 \| index), one register fewer in stage 2 | 0.995 | 0.991 | 0.978 | 1.000 | 0.998 | 0.998 | yes |
| and a comma right after a value read before the close loop | 0.980 | 0.984 | 1.012 | 0.997 | 0.985 | 0.993 | yes |
| and the prefix xor by six shifts instead of PMULL (simdjson 5.2's arm64 kernel does this; a second run, its ratio to the row above times that row's) | 0.980 | 0.977 | 1.007 | 0.988 | 0.976 | 0.984 | yes |
| sentinel indexes after the end, so stage 2 drops two `i < n` tests per step | 1.473 | 1.359 | 1.003 | 1.102 | 1.376 | 1.337 | no |

The sentinel change removed work and cost up to 47%; clang reorganized the inlined string
copy around it. It is the same lesson as Round 2's: in one 3,600-line function, the
register allocation decides more than the instruction count.

What was profiled (Instruments, `xctrace`, leaf samples of `bench time clever parse`):

- **twitter:** stage 1 is 45% of the samples. Its hottest instruction (11%) is the store
  of the fourth index pair, which waits on the index writer's eight-step chain of
  `s & (s - 1)`, behind the movemask and PMULL latency of the block. In stage 2 the
  count, the strings offset and the step counter are spilled and reloaded each step, and
  five register copies run at every step's entry.
- **canada:** the number path. The two hottest loads are `POW10[c]` in the digit runs:
  the count of digits comes from a load, a SWAR test and a count, and the multiplier is a
  table load that waits on it; then the `min(c, len - p)` clamp.

## Round 1 to Round 2

Round 1 is commit 78e2ebe. Its package was built by the same compiler into the same bench
(`PKG=out/r1/json OUT=out/bench-r1 tools/build_bench.sh`) and re-timed by
`bench/run.py --cbench out/bench-r1/bench` just before Round 2's run, in the same session.
The raw samples are in `bench/results/2026-11-23-round1-retimed.json`.
`bench/compare.py` makes the table. The ratios to simdjson and yyjson are each run's own;
the reference libraries' timings drifted by up to 7% between the two runs, and by up to 9%
between these and Round 1's published run (taken at a load average of 2.8, against 3 to
5 here).

Round 1 (`78e2ebe (Round 1)`) and Round 2 (`Round 2`), timed one after the other: load average 3.2 to 5.0 and 5.0 to 4.0.

| file | op | Round 1 GB/s | Round 2 GB/s | R2 / R1 time | vs simdjson R1 | vs simdjson R2 | vs yyjson R1 | vs yyjson R2 |
|---|---|---|---|---|---|---|---|---|
| `twitter` | parse | 3.84 | 3.82 | 1.00 | 1.33 | 1.31 | 1.25 | 1.22 |
| `citm_catalog` | parse | 4.36 | 4.61 | **0.95** | 1.30 | 1.22 | 1.13 | 1.06 |
| `canada` | parse | 1.33 | 1.41 | **0.95** | 1.34 | 1.31 | 1.57 | 1.49 |
| `gsoc-2018` | parse | 5.12 | 5.27 | 0.97 | 1.17 | 1.15 | 0.94 | 0.95 |
| `github_events` | parse | 4.16 | 4.54 | **0.92** | 1.35 | 1.31 | 1.13 | 1.10 |
| `twitterescaped` | parse | 2.50 | 2.68 | **0.93** | 1.42 | 1.37 | 1.45 | 1.46 |
| `twitter` | validate | 4.94 | 5.16 | 0.96 | 1.03 | 1.00 | 0.95 | 0.91 |
| `citm_catalog` | validate | 5.63 | 5.69 | 0.99 | 1.00 | 1.00 | 0.87 | 0.86 |
| `canada` | validate | 2.19 | 2.22 | 0.99 | 0.83 | 0.82 | 0.96 | 0.94 |
| `gsoc-2018` | validate | 7.71 | 7.91 | 0.97 | 0.78 | 0.76 | 0.64 | 0.62 |
| `github_events` | validate | 5.49 | 5.86 | **0.94** | 1.02 | 1.02 | 0.88 | 0.85 |
| `twitterescaped` | validate | 3.31 | 3.56 | **0.93** | 1.06 | 1.03 | 1.13 | 1.10 |
| `twitter` | minify | 14.22 | 14.02 | 1.01 | 1.03 | 1.04 |  |  |
| `citm_catalog` | minify | 13.86 | 13.95 | 0.99 | 1.06 | 1.06 |  |  |
| `canada` | minify | 20.74 | 21.05 | 0.99 | 0.67 | 0.66 |  |  |
| `gsoc-2018` | minify | 17.93 | 18.60 | 0.96 | 0.82 | 0.79 |  |  |
| `github_events` | minify | 14.90 | 15.52 | 0.96 | 0.99 | 0.99 |  |  |
| `twitterescaped` | minify | 20.78 | 21.05 | 0.99 | 0.67 | 0.68 |  |  |
| `twitter` | roundtrip | 2.31 | 2.42 | 0.95 | 0.91 | 0.87 | 1.31 | 1.26 |
| `citm_catalog` | roundtrip | 2.82 | 2.89 | 0.97 | 0.93 | 0.94 | 1.32 | 1.28 |
| `canada` | roundtrip | 0.46 | 0.68 | **0.68** | 1.50 | 1.03 | 2.10 | 1.43 |
| `gsoc-2018` | roundtrip | 3.03 | 3.18 | 0.95 | 1.07 | 1.06 | 0.90 | 0.89 |
| `github_events` | roundtrip | 2.53 | 2.67 | **0.95** | 0.92 | 0.90 | 1.22 | 1.19 |
| `twitterescaped` | roundtrip | 1.69 | 1.75 | 0.96 | 0.98 | 0.98 | 1.31 | 1.28 |

**Bold** in the R2 / R1 column: Round 2 more than 5% faster. Round 1's counts here come
from its re-timed run. Its published run had 8 / 8 / 8 against simdjson and 6 / 1 / 11
against yyjson, so part of the difference between the columns is drift in the reference
timings.

| against | Round 1 faster / tie / slower | Round 2 faster / tie / slower |
|---|---|---|
| simdjson | 8 / 6 / 10 | 8 / 8 / 8 |
| yyjson | 5 / 2 / 11 | 7 / 0 / 11 |
| serde_json | 17 / 1 / 0 | 18 / 0 / 0 |
| sonic-rs | 13 / 1 / 4 | 13 / 1 / 4 |

What changed:

- **Writer (doubles).** Canada's roundtrip takes 0.68 of Round 1's time: 1.50x simdjson
  became 1.03x, and 2.10x yyjson became 1.43x.
  - Schubfach's final choice among its candidates is made by selects. That branch depends
    on the double and mispredicted.
  - A normal double's 16 or 17 digits are written as text once. The trailing zeros are
    counted on the text by one CLZ.
  - The decimal point is placed by moving the text, with no division and no second digit
    conversion.
  - Subnormals keep the general path, which now strips zeros with Dragonbox's
    multiply-and-rotate test.
- **Stage 2.** The scope being read (kind, tape index, count) is in locals, saved on the
  stack only at an open. The key flag is gone (inside an object every step starts with a
  key). Parse got 0 to 8% faster.
- **Stage 1.** The index writer tests the bits left after each eight instead of comparing
  the popcount, which LLVM had computed twice. Stage 1 alone got up to 5% faster (canada).

Each of these was measured and then reverted. Unless the row says otherwise, by
`tools/ab2.sh` (the median of 7 to 9 alternating runs of two builds), against the build
just before it:

| change | where | effect |
|---|---|---|
| separate quote and backslash masks in the string copy (no load of the found byte) | parse, by `tools/ab.sh` (ratio to simdjson, 5 rounds) | gsoc-2018 +8%, the rest within 3% |
| one 64-lane mask of backslashes and quotes (simdjson's arm64 form) | parse | +1 to +4% |
| stage 1 writes the previous block's indexes after classifying the current one (simdjson's pipelining) | stage 1 alone: canada -14%; parse: twitterescaped +9%, canada +2% | lost under parse |
| bit reversal once per block, then CLZ per index (simdjson's arm64 indexer) | stage 1 | 0 to +8% |
| prefix XOR by six shifts instead of PMULL (on top of the pipelined stage 1) | stage 1 | gsoc-2018 +11%, canada +3%, the others -1.5 to -2% |
| no index write for blocks without a token start | parse | +1 to +7% |
| fraction digits from two 8-byte loads and selects, no branch on their count | parse | canada +7% |
| `while (i < n) decreases (n - i)` instead of the step counter (with a runtime progress test for the proof) | parse | canada +5.5%, others +1 to +2% |
| number fast path forced out of line (an `out/` experiment only) | parse, 5 alternating runs | canada +2%, twitter 0% |
| writer: the open container's state in a local | roundtrip | within 1% |
| writer: string blocks tested by a lane-index compare and an any-lane test | roundtrip | within 2% |

docs/DESIGN.md has what these say about the compiler. Stage 1, stage 2 and the number and
string helpers become one C function, and its register allocation moves by several percent
with every edit.

## WebAssembly

`node --no-maglev` (Node 26.13.1, V8). Clever's two modules (`dist/`) against yyjson built by
emscripten with `-O3 -msimd128` (`bench/wasm/yy.c`, using preallocated pool allocators
`yyjson_alc_pool_init` matching native `bench.cpp`), and V8's own `JSON.parse` as a reference
point. `JSON.parse` builds JavaScript objects, so it is not like for like. Medians of 7
rounds of 10 calls (`MODULES=... bench/wasm/run.sh 10 7`); GB/s. Round 4's SIMD128 module
(`git show 749abf3:dist/clever_json.simd.wasm`) ran in the same session (load average 10.4 at
the start to 9.2 at the end). The raw output is in `bench/results/2026-11-25-round5-wasm.txt`
(Round 4's earlier run is in `2026-11-24-round4-wasm.txt` and Round 3's in
`2026-11-24-round3-wasm.txt`).

| file | op | Clever LLVM (SIMD128), Round 4 | Clever LLVM (SIMD128), Round 5 | Clever `--direct` | yyjson (emscripten, pool) | `JSON.parse` | Round 5 SIMD128 / yyjson time |
|---|---|---|---|---|---|---|---|
| twitter | validate | 1.62 | **1.65** | 0.28 | | | |
| twitter | parse | 1.44 | **1.77** | 0.30 | 1.59 | 1.04 | **0.90** |
| twitter | roundtrip | 1.03 | **1.32** | 0.18 | 1.26 | | 0.96 |
| canada | validate | 1.04 | **1.08** | 0.32 | | | |
| canada | parse | 0.92 | **0.98** | 0.32 | 1.65 | 0.70 | 1.69 |
| canada | roundtrip | 0.45 | 0.44 | 0.21 | 0.68 | | 1.54 |
| citm_catalog | validate | 2.45 | 2.42 | 0.37 | | | |
| citm_catalog | parse | 2.20 | **2.39** | 0.36 | 3.65 | 1.29 | 1.53 |
| citm_catalog | roundtrip | 1.69 | **1.73** | 0.31 | 2.57 | | 1.49 |

Round 5's `minLane(v ^ splat(BACKSLASH))` string path, `parseNumericTree`, `eiselLemireK`,
and compact `scope` lifted SIMD128 parse on all three files (`twitter` **1.70x**, `canada`
**1.40x**, `citm_catalog` **1.86x** faster than V8 `JSON.parse`) — beating pool-allocated
emscripten yyjson on `twitter` parse (**0.90x**) and narrowing `citm_catalog` parse from
1.90x to 1.53x. (`twitter` ran as host load tapered from 10.4 to 9.2; `citm_catalog` validate
and `canada` roundtrip were within 1.5% of Round 4.)

The LLVM route builds from the wasm package (`tools/wasm_pkg.sh`: json/ with wasm/'s
files in place of their namesakes), with `CLEVER_WASM_CFLAGS="-O3 -fno-slp-vectorize
-fno-vectorize"`. Four things made Round 2's module slow, and each was measured on
twitter's parse as it was fixed in Round 3 (one run each, GB/s, on the loaded host): 0.085 at the start
of that session.

1. **Table lookups.** `lookup16` has no SIMD128 branch in the C helper and ran lane by
   lane through memory; `clmulLo` ran its 64-step reference loop. wasm/stage1.clvr
   classifies by compares and wasm/utf8.clvr validates UTF-8 by compares (the range check
   that came before the lookup algorithm); the prefix xor is six shifts. With item 2:
   0.085 to 1.08.
2. **The bitmasks.** clang's vectorizers merged a block's four 16-lane `i8x16.bitmask`es
   into one 64-lane mask that wasm32 lowers with 64 `extract_lane`s (1,576 of them in
   Round 2's module, 8 now). Turning them off changed little on its own; it was needed for
   the rest to show.
3. **Bitmasks that are rarely needed.** The backslash mask and the control-character
   mask are made only when an any-lane test (`v128.any_true`) finds one in the block. 1.08
   to 1.19.
4. **`ctz` and `clz`.** Clever's wasm legalization expands both into a six-step binary
   search before clang sees the C. The index writer counts trailing zeros 8 to 16 times
   per block. bits.clvr's de Bruijn forms (a multiply and a 64-entry table) are cheaper, and
   LLVM recognizes the trailing-zero one and emits `i64.ctz` (401 of them in the module).
   1.19 to 1.54.

The `--direct` module is built from json/ as before: it scalarizes every vector, so the
compares only slowed it (0.21 to 0.16 GB/s on twitter's parse), and a word-at-a-time stage 1
and string copy for it are not written. canada stays slow: its stage 1 alone takes 1.0 ms
of the SIMD128 module's 3.3, against 1.5 ms for yyjson's whole parse, and its number path
runs 2 to 3 times slower than natively (`mulHi` is four 64-bit multiplies on wasm32; `clz`
is the smeared de Bruijn form, which LLVM does not turn back into `i64.clz`).

## What still costs speed

- **The three remaining native losses against simdjson (`citm_catalog` validate 1.07x,
  `twitter` minify 1.13x, `github_events` minify 1.06x).** DOM parse now beats or ties
  simdjson on all six files (1W/5T/0L, geomean 1.037x faster) and roundtrip sweeps 6W/0T/0L.
  Validate on `citm_catalog` still runs `stage1(checkEscapes = true)` + the full grammar
  walker; minify on dense-token files (`twitter`, `github_events`) still trails simdjson's
  `vqtbx1q_u8` compaction loop slightly while beating it by ~37% on `canada` and
  `twitterescaped`.
- **`canada` parse against yyjson (1.12x).** Round 5's `parseNumericTree` and `eiselLemireK`
  cut Round 4's 1.22x gap to 1.12x (and flipped `canada` ahead of simdjson at 0.99x), but
  yyjson parses floats in a single pass without stage 1's structural index buffer.
- **Roundtrip against yyjson (1.06x to 1.28x on five files; `gsoc-2018` is 0.73x).**
  Round 5 improved roundtrip across all six files via faster parsing (sweeping simdjson
  6W/0T/0L); the serializer itself was not changed.
- **WebAssembly.** `canada` parse (1.69x) and `citm_catalog` parse/roundtrip (1.53x / 1.49x)
  against pool-allocated emscripten yyjson (while `twitter` parse is now 0.90x yyjson), and
  the `--direct` module throughout (3 to 7 times slower than the SIMD128 one).

## Before this repository

The copied code, measured here first (`bench/results/2026-11-23-baseline-copy.txt`), had
403 trap sites and the same parse ratios within 3%. Its numbers beyond 19 digits were left
as text and its lone surrogates were accepted; both are fixed here.
