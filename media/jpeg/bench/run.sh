#!/usr/bin/env bash
# The benchmarks of BENCHMARKS.md, in process, under the host lock (tools/heavy.sh):
#   1. decoding to RGB8: Clever vs libjpeg-turbo 3.2.1 built from source with
#      -O3 -mcpu=native (its NEON code) vs the Homebrew build vs zune-jpeg vs jpeg-decoder
#      (--release, -C target-cpu=native, LTO), on bench/corpus.c's images and, when present,
#      the real photographs listed in bench/real.txt and out/bench/real/*.jpg
#   2. encoding from RGB8 at quality 85 and 95: Clever vs libjpeg-turbo (the files are
#      checked to be identical first)
#   3. wasm: `clever wasm` (LLVM) and `clever wasm --direct` in Node
# Clever's C and the harnesses: clang -O3 -mcpu=native. Prints raw lines.
#   bench/run.sh [ROUNDS] [MS] [OUT]
# Needs out/third_party/ljt-build/libjpeg.a (README.md, "Benchmarks", says how to build it).
set -euo pipefail
cd "$(dirname "$0")/.."
ROUNDS=${1:-15}
MS=${2:-100}
OUT=${3:-out/bench}
C=tools/clever.sh
J=${JPEG_TURBO:-/opt/homebrew/opt/jpeg-turbo}
T=${LJT:-out/third_party}
mkdir -p "$OUT/corpus"
clang -O2 -w -I "$J/include" bench/corpus.c -L "$J/lib" -ljpeg -lm -o "$OUT/corpus_gen" && "$OUT/corpus_gen" "$OUT/corpus" > /dev/null
CLEVER_TV=strict $C c src/api.clvr -o "$OUT/jpeg.c" > /dev/null
$C header src/api.clvr -o "$OUT/clever_jpeg.h"
CLEVER_TV=strict $C wasm src/api.clvr -o "$OUT/jpeg.llvm.wasm"
CLEVER_TV=strict $C wasm src/api.clvr --direct -o "$OUT/jpeg.direct.wasm"
(cd bench/rust && RUSTFLAGS="-C target-cpu=native" cargo build --release -q)
R=bench/rust/target/release/librustjpeg_bench.a
FLAGS=(-O3 -mcpu=native -w -I "$OUT")
clang "${FLAGS[@]}" -I "$T/ljt-build" -I "$T/ljt-src/src" -DWITH_RUST bench/c/decbench.c "$OUT/jpeg.c" "$R" "$T/ljt-build/libjpeg.a" -o "$OUT/decbench"
clang "${FLAGS[@]}" -I "$J/include" bench/c/decbench.c "$OUT/jpeg.c" -L "$J/lib" -ljpeg -o "$OUT/decbench_brew"
clang "${FLAGS[@]}" -I "$T/ljt-build" -I "$T/ljt-src/src" bench/c/encbench.c "$OUT/jpeg.c" "$T/ljt-build/libjpeg.a" -o "$OUT/encbench"
IMAGES=("$OUT"/corpus/*.jpg)
while IFS= read -r p; do [[ -z $p || $p == \#* ]] && continue; [[ -f $p && $p == *.jp*g ]] && IMAGES+=("$p"); done < bench/real.txt
for p in "$OUT"/real/*.jpg; do [[ -f $p ]] && IMAGES+=("$p"); done
echo "== host: $(sysctl -n machdep.cpu.brand_string), load $(uptime | sed 's/.*averages: //')"
echo "== decode, libjpeg-turbo built -O3 -mcpu=native (MP/s; ratios are other/clever times, above 1 Clever faster)"
tools/heavy.sh "$OUT/decbench" "$ROUNDS" "$MS" "${IMAGES[@]}"
echo "== decode, Homebrew libjpeg-turbo"
tools/heavy.sh "$OUT/decbench_brew" "$ROUNDS" "$MS" "${IMAGES[@]}"
echo "== encode"
tools/heavy.sh "$OUT/encbench" "$ROUNDS" "$MS" "${IMAGES[@]}"
echo "== wasm (Node $(node --version))"
tools/heavy.sh node bench/wasm/bench.mjs "$OUT/jpeg.llvm.wasm" "$OUT/jpeg.direct.wasm" 5 "$MS" "$OUT"/corpus/photo-1080p-q85-420.jpg "$OUT"/corpus/photo-1080p-q95-444.jpg "$OUT"/corpus/thumb-256-q85-420.jpg
echo "== load after: $(uptime | sed 's/.*averages: //')"
