#!/usr/bin/env bash
# The benchmarks of BENCHMARKS.md, in process, under the host lock (tools/heavy.sh):
#   1. PNG decoding: Clever (FMT_RAW) vs libpng 1.6.59 (its zlib: the system's 1.2.12) vs
#      the Rust png crate (Transformations::IDENTITY), on bench/corpus.c's images and, when
#      present, a fixed list of real PNGs shipped with macOS (bench/real.txt; not
#      redistributed, so not in the repository)
#   2. PNG encoding: Clever at levels 6 and 1 vs libpng (default and level 1) vs png
#      (Balanced, Fast)
#   3. standalone inflate / deflate on the images' zlib streams and filtered data: Clever vs
#      zlib vs flate2 vs fdeflate
#   4. wasm: `clever wasm --direct` vs `clever wasm` (LLVM) in Node
# Clever's C and the harnesses: clang -O3 -mcpu=native; Rust: -C target-cpu=native, LTO;
# libpng: the Homebrew build. Prints raw lines; bench/report.py makes the tables.
#   bench/run.sh [ROUNDS] [MS] [OUT]
set -euo pipefail
cd "$(dirname "$0")/.."
ROUNDS=${1:-15}
MS=${2:-100}
OUT=${3:-out/bench}
C=tools/clever.sh
PNGI=/opt/homebrew/opt/libpng/include
PNGL=/opt/homebrew/opt/libpng/lib
mkdir -p "$OUT/corpus"
clang -O2 -w -I "$PNGI" bench/corpus.c -L "$PNGL" -lpng16 -lz -lm -o "$OUT/corpus_gen" && "$OUT/corpus_gen" "$OUT/corpus" > /dev/null
CLEVER_TV=strict $C c src/api.clvr -o "$OUT/png.c" > /dev/null
$C header src/api.clvr -o "$OUT/png_clever.h"
CLEVER_TV=strict $C wasm src/api.clvr -o "$OUT/png.llvm.wasm"
CLEVER_TV=strict $C wasm src/api.clvr --direct -o "$OUT/png.direct.wasm"
(cd bench/rust && RUSTFLAGS="-C target-cpu=native" cargo build --release --offline -q)
R=bench/rust/target/release/librustpng_bench.a
sed 's/^int main(/static int pngcheck_main(/' tests/c/pngcheck.c > "$OUT/pngcheck_lib.c"
FLAGS=(-O3 -mcpu=native -w -I "$OUT" -I "$PNGI")
clang "${FLAGS[@]}" -DWITH_RUST bench/c/decbench.c "$OUT/png.c" "$R" -L "$PNGL" -lpng16 -lz -o "$OUT/decbench"
clang "${FLAGS[@]}" bench/c/encbench.c "$OUT/pngcheck_lib.c" "$OUT/png.c" "$R" -L "$PNGL" -lpng16 -lz -o "$OUT/encbench"
clang "${FLAGS[@]}" bench/c/zbench.c "$OUT/png.c" "$R" -lz -o "$OUT/zbench"
IMAGES=("$OUT"/corpus/*.png)
while IFS= read -r p; do [[ -z $p || $p == \#* ]] && continue; [[ -f $p ]] && IMAGES+=("$p"); done < bench/real.txt
echo "== host: $(sysctl -n machdep.cpu.brand_string), load $(uptime | sed 's/.*averages: //')"
echo "== decode (MB/s of decoded bytes; libpng/clever and rust/clever: time ratios, above 1 Clever faster)"
tools/heavy.sh "$OUT/decbench" "$ROUNDS" "$MS" "${IMAGES[@]}"
echo "== encode"
tools/heavy.sh "$OUT/encbench" "$ROUNDS" "$MS" "${IMAGES[@]}"
echo "== zlib"
tools/heavy.sh "$OUT/zbench" "$ROUNDS" "$MS" "$OUT"/corpus/photo-1920x1080-rgb.png "$OUT"/corpus/ui-1920x1080-rgba.png "$OUT"/corpus/photo-3840x2160-rgba.png
echo "== wasm (Node $(node --version))"
tools/heavy.sh node --no-maglev bench/wasm/bench.mjs "$OUT/png.direct.wasm" "$OUT/png.llvm.wasm" "$ROUNDS" "$MS" "$OUT"/corpus/ui-1920x1080-rgba.png "$OUT"/corpus/photo-1920x1080-rgb.png "$OUT"/corpus/sprite-512x512-pal8.png
echo "== load after: $(uptime | sed 's/.*averages: //')"
