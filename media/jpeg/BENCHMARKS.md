# Benchmarks

One run of `bench/run.sh 15 100` on an Apple M5 Max, branch `feat/encode-hillclimb` (based
on `main` @ `702e16f`), single thread, in process. Every number below is verbatim from
that run ([bench/results/bench-encode-hillclimb.log](bench/results/bench-encode-hillclimb.log));
nothing is a best case picked from several runs.

## Cycles and instructions, branch `perf/c2-lib-jpeg`

`bench/ab.sh` (`bench/c/cyclebench.c`): retired instructions and cycles per pixel read in
process, the minimum over 6 (M5) or 7 (Zen 5) rounds, the codecs alternating, outputs
compared byte for byte with libjpeg-turbo 3.2.1's first. "Before" is `bad5ac5`. The M5 Max was
heavily loaded (load average about 200), so its cycles carry several percent of noise in single rows;
the instruction counts do not. The Zen 5 machine is a virtual machine without hardware counters: its
ratios are pinned wall time, against the distribution's libjpeg-turbo 3.2.1 (AVX2), Clever's C
built with `-O3 -march=native`. Ratios above 1: this branch is faster.

| Geometric mean of 11 images | vs libjpeg-turbo | vs before | instructions vs before |
|---|---:|---:|---:|
| M5 Max decode | 1.240x | 1.273x | 1.226x |
| M5 Max encode q85 | 1.161x | 1.065x | 1.112x |
| Zen 5 decode | 1.090x | 1.065x | n/a |
| Zen 5 encode q85 | **0.709x** | 1.071x | n/a |

| Image | M5 decode insn/px: before, now, turbo | M5 decode vs turbo | M5 encode insn/px: before, now, turbo | M5 encode vs turbo | Zen 5 decode vs turbo | Zen 5 encode vs turbo |
|---|---:|---:|---:|---:|---:|---:|
| gray-2048-q85 | 18.72, 15.37, 17.76 | 1.661x | 17.35, 15.66, 21.01 | 1.608x | 1.152x | 0.999x |
| photo-1080p-q50-420 | 19.02, 16.35, 15.09 | 1.070x | 20.66, 18.16, 21.18 | 1.143x | 1.013x | 0.637x |
| photo-1080p-q75-422 | 25.52, 22.42, 21.83 | 1.043x | 28.16, 24.85, 29.06 | 1.133x | 1.017x | 0.658x |
| photo-1080p-q85-420-prog | 72.65, 41.23, 49.97 | 1.213x | 25.10, 22.65, 24.87 | 1.027x | 0.994x | 0.683x |
| photo-1080p-q85-420-rst | 28.03, 23.09, 23.41 | 1.240x | 25.14, 22.60, 24.85 | 1.083x | 1.096x | 0.678x |
| photo-1080p-q85-420 | 28.02, 23.09, 21.59 | 1.067x | 25.11, 22.60, 24.85 | 0.951x | 1.041x | 0.678x |
| photo-1080p-q95-444 | 62.04, 51.85, 54.74 | 1.385x | 40.84, 35.78, 42.22 | 1.240x | 1.200x | 0.670x |
| photo-4k-q90-420 | 31.16, 25.32, 24.85 | 1.282x | 27.04, 24.57, 26.25 | 1.073x | 1.098x | 0.686x |
| thumb-256-q85-420 | 32.61, 28.81, 25.96 | 0.995x | 27.56, 24.99, 27.69 | 1.503x | 0.982x | 0.636x |
| ui-1080p-q85-420 | 41.87, 34.98, 36.81 | 1.259x | 36.95, 34.45, 33.87 | 1.130x | 1.208x | 0.789x |
| ui-1080p-q90-444 | 49.31, 43.63, 48.86 | 1.612x | 52.83, 47.98, 51.32 | 1.034x | 1.220x | 0.747x |

Losses: encoding on x86-64, on 10 of 11 images and by a wide margin (docs/DESIGN.md says why);
the thumbnail decode (0.995x and 0.982x) and the synthetic progressive decode on Zen 5 (0.994x) are ties at best; one M5
encode row (`photo-1080p-q85-420`, 0.951x) is below 1 here with 9% fewer instructions than
libjpeg-turbo, and measured 1.126x and 1.159x in two earlier runs.

The sections below are the last full `bench/run.sh` run, from before this branch; it needs a
quiet machine to be repeated.

## Summary (`feat/encode-hillclimb`)

- **Encoding, against libjpeg-turbo 3.2.1 (NEON assembly, built `-O3 -mcpu=native`):**
  Clever is faster on **24 of 26 encodes** (`24W / 0T / 2L`), geometric mean **1.081x**,
  range **0.947x to 1.441x** (up from 0.870x, `2W / 0T / 24L` on the same 26 encodes in
  the `main` baseline, and 0.87x across 38 encodes including the 8 private camera photos).
  The only two losses are the 256x256 thumbnail (`0.959x` at q85, `0.947x` at q95, up from
  `0.735x` / `0.728x`). Every 1080p, 4K, grayscale, 4:2:0, 4:2:2, 4:4:4, and Apple real
  photograph encode is a win (`1.021x` to `1.441x`), with byte-identical output.
- **Decoding, against libjpeg-turbo 3.2.1 (NEON assembly, built `-O3 -mcpu=native`):**
  Clever is faster on **14 of 16 images** (`14W / 0T / 2L`), geometric mean **1.101x**,
  range **0.930x to 1.243x** — zero decode regression (same 16 images on `main`: 1.104x,
  `14W / 0T / 2L`; no decoder source files were modified). The two losses remain the
  synthetic progressive image (`0.930x`) and the 256x256 thumbnail (`0.955x`). Against the
  Homebrew build of 3.2.1: faster on **15 of 16** (`15W / 0T / 1L`), geometric mean
  **1.138x** (`0.943x` to `1.286x`); only the thumbnail is a loss.
- **Decoding, against zune-jpeg 0.5.15:** faster on all **15 of 15** images compared,
  geometric mean **1.320x** (`1.116x` to `1.478x`).
- **Decoding, against jpeg-decoder 0.3.2:** faster on all **16 of 16** images, geometric
  mean **2.278x** (`1.528x` to `3.698x`).
- **Wasm:** the LLVM route decodes at about three quarters of native speed (`490.5`,
  `202.3`, `478.2 MP/s`). Its encoder (`62.4`, `34.0`, `58.0 MP/s`) is slower than the
  earlier baseline (`117.0`, `65.3`, `109.4 MP/s`) because the native ARM64 NEON `lookup64`
  zig-zag/packing path expands to multi-swizzle sequences on Wasm SIMD128; `--direct`
  encoding (`109.7`, `62.2`, `104.2 MP/s`) is unchanged to slightly faster.

Ratios are the other library's time over Clever's: above 1 Clever is faster.

## Method

- Machine: Apple M5 Max, macOS, one thread. The machine was shared and busy: the load
  average was `6.72` (`6.72 5.33 4.68`) before the run and `6.07` (`6.07 5.60 4.95`)
  after. The harnesses ran under the host lock (`tools/heavy.sh`), which serializes heavy
  jobs across lock users. Absolute MP/s would be higher on an idle machine; the ratios are
  protected by alternating runs within each round.
- Each image is timed in 15 rounds. A round times each codec for at least 100 ms and takes
  its mean time per call. The order of the codecs rotates every round. The reported MP/s
  is the median round; the reported ratio is the **median of the per-round ratios**, so
  the two codecs of a ratio always ran next to each other.
- Before timing, outputs are checked. Clever's decoded pixels and encoded JPEGs must equal
  libjpeg-turbo's byte for byte. zune-jpeg's and jpeg-decoder's must have the right size
  and differ from libjpeg-turbo's by at most 24 in any sample (largest seen: 4). zune-jpeg
  did not pass this check on the grayscale image and is not timed there (n/a).
- All decode to RGB8 (gray for the grayscale image) from memory to a caller's buffer.
  Clever's time includes nothing but the decode/encode call: the workspace is allocated
  once. libjpeg-turbo's time includes creating and destroying its compress/decompress
  object, as any caller pays.
- Builds: Clever's generated C and the harnesses, `clang -O3 -mcpu=native`;
  libjpeg-turbo 3.2.1 from source, `-O3 -mcpu=native`, with its NEON code, and the
  Homebrew bottle of 3.2.1; Rust crates `--release`, `-C target-cpu=native`, LTO.
  libjpeg-turbo runs with its defaults (accurate integer IDCT/FDCT, fancy upsampling),
  which is what Clever reproduces.
- Images: eleven generated by `bench/corpus.c` (a synthetic photograph-like image and a
  synthetic user-interface image at several sizes, qualities and layouts) and five
  photographs shipped with macOS and Apple's apps (`bench/real.txt`): 16 decode images and
  26 baseline encode runs (13 baseline images x qualities 85 and 95). The eight private
  camera photographs in `out/bench/real/` from the original `b7610db` run are not
  redistributed and were not present in this checkout.
- Encoding: the image's decoded pixels are encoded at quality 85 and 95 with the image's
  own layout, baseline, Annex K tables. The two encoders' files are checked to be
  identical before timing; the order alternates every round; medians as above.
- Wasm: Node v24.14.1, 5 rounds of 100 ms, the two modules alternating, medians; error
  codes and output bytes are verified against each other before timing.

## Decoding (MP/s; in brackets the ratio to Clever)

| Image | MP | Clever | libjpeg-turbo (native build) | libjpeg-turbo (Homebrew) | zune-jpeg | jpeg-decoder |
|---|---:|---:|---:|---:|---:|---:|
| gray-2048-q85 | 4.19 | 947.2 | 784.3 (1.208x) | 1.247x | n/a | 620.4 (1.528x) |
| photo-1080p-q50-420 | 2.07 | 1068.2 | 1049.2 (1.013x) | 1.030x | 827.6 (1.292x) | 304.6 (3.514x) |
| photo-1080p-q75-422 | 2.07 | 762.0 | 722.2 (1.052x) | 1.049x | 557.1 (1.368x) | 231.4 (3.295x) |
| photo-1080p-q85-420-prog | 2.07 | 256.2 | 278.5 (0.930x) | 1.049x | 228.9 (1.116x) | 140.5 (1.823x) |
| photo-1080p-q85-420-rst | 2.07 | 633.6 | 597.6 (1.059x) | 1.088x | 504.5 (1.264x) | 230.5 (2.673x) |
| photo-1080p-q85-420 | 2.07 | 642.7 | 629.9 (1.035x) | 1.046x | 517.7 (1.278x) | 243.2 (2.707x) |
| photo-1080p-q95-444 | 2.07 | 258.1 | 218.4 (1.183x) | 1.201x | 187.9 (1.382x) | 135.7 (1.913x) |
| photo-4k-q90-420 | 8.29 | 565.7 | 538.2 (1.049x) | 1.077x | 440.6 (1.283x) | 236.4 (2.393x) |
| thumb-256-q85-420 | 0.07 | 625.2 | 625.7 (0.955x) | 0.943x | 503.2 (1.234x) | 159.1 (3.698x) |
| ui-1080p-q85-420 | 2.07 | 391.8 | 333.7 (1.123x) | 1.167x | 273.4 (1.417x) | 160.6 (2.394x) |
| ui-1080p-q90-444 | 2.07 | 239.7 | 211.6 (1.147x) | 1.218x | 165.1 (1.478x) | 107.2 (2.262x) |
| apple-wallpaper (3840x2160, 4:4:4) | 8.29 | 183.9 | 147.9 (1.243x) | 1.286x | 127.6 (1.442x) | 93.9 (1.956x) |
| apple-photo-a (4050x2379, 4:4:4) | 9.63 | 238.3 | 194.8 (1.200x) | 1.239x | 178.8 (1.353x) | 123.7 (1.909x) |
| apple-photo-b (3132x2088, 4:4:4) | 6.54 | 282.8 | 234.8 (1.187x) | 1.246x | 205.3 (1.378x) | 131.3 (2.128x) |
| apple-photo-c (2880x1920, progressive 4:4:4) | 5.53 | 152.5 | 134.7 (1.133x) | 1.174x | 117.8 (1.288x) | 88.4 (1.724x) |
| apple-photo-d (1395x928, progressive 4:4:4) | 1.29 | 132.0 | 113.8 (1.163x) | 1.213x | 104.2 (1.269x) | 73.4 (1.797x) |

Where Clever loses or is close on decoding (unchanged from `main`):

- **Synthetic progressive (`0.930x` native, `1.049x` Homebrew).** The two libjpeg-turbo
  builds disagree on this image; the two real progressive Apple photographs remain solid
  wins (`1.133x` and `1.163x`).
- **Thumbnail (`0.955x` native, `0.943x` Homebrew).** Consistent loss due to the fixed
  cost of building Clever's Huffman lookup tables on a 13 KB file.
- **Low-detail 4:2:0 (`photo-1080p-q50-420`: `1.013x`).** Close to a tie; the margin grows
  with stream density (`1.123x` to `1.243x` on UI and 4:4:4 photographs).

## Encoding (MP/s)

| Source image | Layout | Quality | MP | Clever | libjpeg-turbo | ratio |
|---|---|---:|---:|---:|---:|---:|
| gray-2048-q85 | gray | 85 | 4.19 | 1073.6 | 748.2 | 1.434x |
| gray-2048-q85 | gray | 95 | 4.19 | 988.7 | 688.5 | 1.441x |
| photo-1080p-q50-420 | 420 | 85 | 2.07 | 855.2 | 812.4 | 1.065x |
| photo-1080p-q50-420 | 420 | 95 | 2.07 | 814.6 | 774.3 | 1.052x |
| photo-1080p-q75-422 | 422 | 85 | 2.07 | 618.6 | 569.9 | 1.070x |
| photo-1080p-q75-422 | 422 | 95 | 2.07 | 589.0 | 546.8 | 1.068x |
| photo-1080p-q85-420-rst | 420 | 85 | 2.07 | 699.1 | 670.4 | 1.044x |
| photo-1080p-q85-420-rst | 420 | 95 | 2.07 | 647.3 | 587.1 | 1.085x |
| photo-1080p-q85-420 | 420 | 85 | 2.07 | 704.5 | 673.6 | 1.046x |
| photo-1080p-q85-420 | 420 | 95 | 2.07 | 694.1 | 638.9 | 1.097x |
| photo-1080p-q95-444 | 444 | 85 | 2.07 | 424.7 | 401.4 | 1.066x |
| photo-1080p-q95-444 | 444 | 95 | 2.07 | 291.3 | 285.2 | 1.021x |
| photo-4k-q90-420 | 420 | 85 | 8.29 | 654.0 | 632.0 | 1.035x |
| photo-4k-q90-420 | 420 | 95 | 8.29 | 636.2 | 596.2 | 1.068x |
| thumb-256-q85-420 | 420 | 85 | 0.07 | 764.9 | 795.4 | 0.959x |
| thumb-256-q85-420 | 420 | 95 | 0.07 | 745.4 | 786.4 | 0.947x |
| ui-1080p-q85-420 | 420 | 85 | 2.07 | 546.8 | 509.1 | 1.073x |
| ui-1080p-q85-420 | 420 | 95 | 2.07 | 534.1 | 477.2 | 1.119x |
| ui-1080p-q90-444 | 444 | 85 | 2.07 | 379.7 | 352.0 | 1.085x |
| ui-1080p-q90-444 | 444 | 95 | 2.07 | 372.8 | 333.5 | 1.112x |
| apple-wallpaper (3840x2160, 4:4:4) | 444 | 85 | 8.29 | 456.8 | 432.0 | 1.056x |
| apple-wallpaper (3840x2160, 4:4:4) | 444 | 95 | 8.29 | 382.7 | 360.0 | 1.064x |
| apple-photo-a (4050x2379, 4:4:4) | 444 | 85 | 9.63 | 436.7 | 418.3 | 1.044x |
| apple-photo-a (4050x2379, 4:4:4) | 444 | 95 | 9.63 | 374.3 | 359.3 | 1.059x |
| apple-photo-b (3132x2088, 4:4:4) | 444 | 85 | 6.54 | 517.4 | 485.1 | 1.068x |
| apple-photo-b (3132x2088, 4:4:4) | 444 | 95 | 6.54 | 422.6 | 400.9 | 1.047x |

Clever's encoder beats libjpeg-turbo 3.2.1 NEON on **24 of 26 encodes** (`1.081x`
geometric mean), with byte-identical output on every run. The biggest gains over `main`
come on high-entropy UI images (`ui-1080p-q90-444` q85: `0.750x` -> `1.085x`, +45%;
`ui-1080p-q85-420` q95: `0.788x` -> `1.119x`, +42%) and grayscale (`1.039x`/`1.064x` ->
`1.434x`/`1.441x`). Where Clever still loses or is close:

- **Thumbnail (`0.959x` at q85, `0.947x` at q95).** Improved by ~30% from `0.735x` /
  `0.728x`, but still ~4–5% behind on a 0.07 MP (~85 us) encode where per-call header and
  table setup is a larger share of total runtime.
- **Dense 4:4:4 q95 photo (`photo-1080p-q95-444`: `1.021x`).** Narrow win on the densest
  synthetic 4:4:4 stream; all three real 4:4:4 Apple photographs win by `1.044x` to
  `1.068x`.

## Wasm (MP/s, Node v24.14.1)

| Image | LLVM decode | LLVM encode | direct decode | direct encode |
|---|---:|---:|---:|---:|
| photo-1080p-q85-420 | 490.5 | 62.4 | 117.5 | 109.7 |
| photo-1080p-q95-444 | 202.3 | 34.0 | 70.7 | 62.2 |
| thumb-256-q85-420 | 478.2 | 58.0 | 112.4 | 104.2 |

`clever wasm` (LLVM, SIMD128) decodes at roughly 76% to 78% of native speed (unchanged).
Its encoder (`34.0` to `62.4 MP/s`) is slower than the `main` baseline (`65.3` to
`117.0 MP/s`) because `fdctQuant`'s NEON-oriented `lookup64` zig-zag and coefficient
packing expands to multiple `i8x16.swizzle` + blend sequences under Wasm SIMD128.
`clever wasm --direct` (Clever's scalar emitter) is similar to `main` for both decoding
and encoding (`109.7` vs `107.2 MP/s` on `photo-1080p-q85-420`). Both routes produce the
exact same bytes as native and libjpeg-turbo.

## Reproducing

`bench/run.sh [ROUNDS] [MS]` after building libjpeg-turbo as README.md describes. The
generated images are reproducible; the Apple-shipped photographs are used when present;
further photographs can be placed in `out/bench/real/`.
