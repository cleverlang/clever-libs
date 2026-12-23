# Benchmarks

clever-passwd against **zxcvbn 4.4.2** (the npm package in the bench harness's
`rivals/node_modules`, which is also the differential oracle), per password, in Node.

## Native build, 24 December 2026

The C build (`clever c`, Clever 0.4.2) before and after the speed work of this date, and the Rust
crate [zxcvbn 3.1.2](https://crates.io/crates/zxcvbn) (`opt-level=3`, LTO, one codegen unit), in
µs per password on the four sets described below.

- **Host:** AMD Zen 5 (Linux), one pinned core under the host's timing lock, clang 23 `-O3
  -march=x86-64-v3`. Best pass of 25 (`long`: 2; Rust: 3, and 1 on `long`).
- **Build timed:** the one of the second commit of this work (`95a610f`, except where the soft
  multiply rounds). The later commits have no confirmed
  time on this machine: they take a further 2 to 15% off the instruction counts, but the timing
  lock was too contended to repeat the run, and one lone reading of the third commit was slower
  (1.61 µs on `common`, one run). To be measured again.
- **Checking:** the whole result buffer of every password is byte for byte the same before and
  after, also on 7,253 further passwords from the differential test (the last commit on arm64; on
  x86-64 the build timed here). The Rust
  crate is another implementation with its own differences, so its scores are not compared.

| set | before | after | speed-up | Rust zxcvbn 3.1.2 | Rust / after |
|---|---:|---:|---:|---:|---:|
| common | 3.12 | 1.27 | 2.46x | 24.5 | 19x |
| typical | 7.16 | 3.08 | 2.32x | 75.2 | 24x |
| random | 5.01 | 2.16 | 2.32x | 87.0 | 40x |
| long | 799 | 207 | 3.86x | 13,107 | 63x |

Retired instructions per password on Apple M5 Max (load-insensitive, start-up subtracted):

| set | before | after | ratio |
|---|---:|---:|---:|
| common | 31,619 | 12,274 | 2.58x |
| typical | 69,193 | 26,093 | 2.65x |
| random | 58,061 | 19,454 | 2.98x |
| long (first 40) | 7,700,887 | 1,814,633 | 4.24x |

The wasm builds through the JavaScript wrapper (full result object, Node, same Zen 5 core, best
round), the same build as above:

| set | LLVM before | LLVM after | direct before | direct after |
|---|---:|---:|---:|---:|
| common | 6.84 | 4.36 | 12.22 | 5.62 |
| typical | 13.78 | 8.24 | 22.70 | 10.49 |
| random | 9.42 | 4.69 | 16.91 | 6.39 |
| long | 1265 | 409 | 2377 | 603 |

**Cost:** the trie now takes 9 bytes a node instead of 6 (2.1 MB instead of 1.4 MB in memory,
1,084 KB instead of 863 KB gzipped when shipped prebuilt), and its format is version 2: a
`clever_passwd_dict.bin` from an earlier build is refused (`ERR_DICT`) and must be replaced. The
text lists did not change. The workspace grew by 1% (1,684,024 bytes).

The sections below describe the earlier build.

## Method

- **Script:** `/Users/betterclever/projects/clever/bench-clevertools/bench-passwd.mjs`, run as
  `tools/heavy.sh node .../bench-passwd.mjs`. The host lock means no other benchmark, build or
  test ran at the same time. The raw output is reproduced below.
- **Host:** Apple M5 Max, macOS. Node v24.14.1 (V8). The load average was about 5–7, from
  other sessions' light work.
- **Builds:** `dist/clever_passwd.wasm` is the LLVM route (`clever wasm --via-c`, clang -O3
  -msimd128). `dist/clever_passwd.direct.wasm` is `clever wasm --direct`. Compiler: cleverlang
  `79f63e4`, binary sha256 `ac8d728d5f16…`.
- **Contestants:**
  - `zxcvbn(pw)`.
  - clever-passwd through `js/clever_passwd.mjs`, building zxcvbn's **full result object**
    (strings, sequence, crack-time display), on the LLVM wasm and on the direct wasm.
  - The bare core call (`raw`: result codes only) on the LLVM wasm.
- **Sets** (fixed seeds, the same passwords for everyone):
  - `common`: 1,000 draws from zxcvbn's top 10,000 passwords.
  - `typical`: 1,000 word/name combinations with capitals, l33t, digits and years.
  - `random`: 1,000 random strings of 8–24 characters with mixed classes.
  - `long`: 200 passwords of 60–200 units. clevertools caps input at 200.
- **Checking:** every result is first checked equal to zxcvbn's (guesses, score, feedback,
  crack-time display) on all 3,200 passwords, for both wasm builds.
- **Timing:** `lib.mjs` `race`. Contestants rotate each round, and each runs at least 300 ms
  per round. The reported value is the median of 7 rounds (3 for `long`, where one zxcvbn pass
  over the set takes about a minute), divided by the set size.
- **Ratio:** zxcvbn time / clever time. Above 1 means clever-passwd is faster.

## Results

```
outputs equal to zxcvbn's on all 3200 passwords; node v24.14.1
```

| set | passwords | zxcvbn µs/pw | clever (LLVM wasm, full result) | ratio | clever (direct wasm) | ratio | core call only (LLVM) | ratio |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| common | 1000 | 54.2 | 2.88 | 18.79x | 5.25 | 10.33x | 2.69 | 20.15x |
| typical | 1000 | 281 | 7.10 | 39.62x | 11.0 | 25.53x | 6.21 | 45.28x |
| random | 1000 | 440 | 5.05 | 87.09x | 8.70 | 50.59x | 4.88 | 90.15x |
| long | 200 | 370333 | 985 | 375.92x | 1698 | 218.09x | 974 | 380.36x |

Geomean ratio: LLVM 70.26x, direct 41.30x, core 74.78x. The target was at least 5x, and every
row beats it. This run is commit `1645132`.

An earlier run (commit `38d7ce2`, before the l33t-table report fix, under the same lock)
measured these LLVM ratios:

| set | LLVM ratio |
|---|---:|
| common | 19.14x |
| typical | 42.10x |
| random | 107.00x |
| long | 430.91x |

Its geomean was 78.07x. In both runs zxcvbn's times move more than ours, by up to 1.8x on
`random` (792 against 440 µs). Read the ratios to about ±20%.

- **Why the gap grows with length.** zxcvbn re-runs the dictionary matcher for every l33t
  substitution table (up to hundreds) and tests every substring against every list with
  JavaScript objects. clever-passwd walks one trie from each start (at most 23 steps) and
  does no allocation. On long passwords full of l33t characters, zxcvbn takes up to 1.8 s for
  one password. clever-passwd takes about 1 ms on average.
- **Ties.** None.

## Losses and costs

- **direct wasm vs LLVM wasm.** The direct build is 1.5–1.8x slower than the LLVM build. It
  is still 10–218x faster than zxcvbn.
- **Download size.**

  | asset | raw | gzip -9 | brotli -q 11 |
  |---|---:|---:|---:|
  | clever_passwd.wasm | 162 KB | 76 KB | 65 KB |
  | clever_passwd_lists.txt | 793 KB | 387 KB | 349 KB |
  | zxcvbn.js (everything) | 822 KB | 398 KB | n/a |

  wasm plus lists comes to about 463 KB gzipped, against 398 KB for zxcvbn's single bundle:
  about 16% more bytes to download. The prebuilt trie (`clever_passwd_dict.bin`, 2.1 MB,
  1,084 KB gzipped) saves the build step but is a larger download, so the text lists are the
  recommended asset.
- **Start-up.** Building the trie from the lists' text takes about 32 ms in wasm (once per
  page; `tests/build.mjs`). With the prebuilt trie, compile, instantiate and copy take 0.5 ms.
- **Memory.** The workspace is about 1 MiB. Linear memory is about 2.1 MB for the trie plus
  the workspace.
- **Truncation.** Passwords longer than 256 UTF-16 units are analysed on their first 256
  units. zxcvbn analyses everything (and is very slow there). clevertools caps input at 200
  units, so the limit does not bind.
