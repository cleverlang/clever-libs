# Benchmarks

clever-passwd against **zxcvbn 4.4.2** (the npm package in the bench harness's
`rivals/node_modules`, which is also the differential oracle), per password, in Node.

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
| common | 1000 | 56.8 | 2.97 | 19.14x | 5.15 | 11.01x | 2.58 | 22.00x |
| typical | 1000 | 283 | 6.72 | 42.10x | 10.9 | 25.85x | 6.03 | 46.91x |
| random | 1000 | 792 | 7.40 | 107.00x | 13.3 | 59.58x | 6.92 | 114.44x |
| long | 200 | 281683 | 654 | 430.91x | 1076 | 261.86x | 654 | 430.49x |

Geomean ratio: LLVM 78.07x, direct 45.90x, core 84.44x. The target was at least 5x, and every
row beats it.

- **Why the gap grows with length.** zxcvbn re-runs the dictionary matcher for every l33t
  substitution table (up to hundreds) and tests every substring against every list with
  JavaScript objects. clever-passwd walks one trie from each start (at most 23 steps) and
  does no allocation. On long passwords full of l33t characters, zxcvbn takes up to 1.8 s for
  one password. clever-passwd stays under about 1.5 ms.
- **Ties.** None.

## Losses and costs

- **direct wasm vs LLVM wasm.** The direct build is 1.6–1.7x slower than the LLVM build. It
  is still 11–262x faster than zxcvbn.
- **Download size.**

  | asset | raw | gzip -9 | brotli -q 11 |
  |---|---:|---:|---:|
  | clever_passwd.wasm | 162 KB | 76 KB | 65 KB |
  | clever_passwd_lists.txt | 793 KB | 387 KB | 349 KB |
  | zxcvbn.js (everything) | 822 KB | 398 KB | n/a |

  wasm plus lists comes to about 463 KB gzipped, against 398 KB for zxcvbn's single bundle:
  about 16% more bytes to download. The prebuilt trie (`clever_passwd_dict.bin`, 1.4 MB,
  863 KB gzipped) saves the build step but is a larger download, so the text lists are the
  recommended asset.
- **Start-up.** Building the trie from the lists' text takes about 32 ms in wasm (once per
  page; `tests/build.mjs`). With the prebuilt trie, compile, instantiate and copy take 0.5 ms.
- **Memory.** The workspace is about 1 MiB. Linear memory is about 1.4 MB for the trie plus
  the workspace.
- **Truncation.** Passwords longer than 256 UTF-16 units are analysed on their first 256
  units. zxcvbn analyses everything (and is very slow there). clevertools caps input at 200
  units, so the limit does not bind.
