#!/usr/bin/env bash
# The benchmarks of BENCHMARKS.md, in process, under the host lock (tools/heavy.sh):
#   1. decompression: Clever (clever_zstd_decompress_ws) vs libzstd (ZSTD_decompressDCtx with
#      a reused DCtx, and ZSTD_decompress) on frames the zstd CLI makes of the corpus
#      (bench/corpus.py) at levels 1, 3, 9 and 19 (with the CLI's default checksum);
#   2. compression: Clever (clever_zstd_compress_ws) vs libzstd (ZSTD_compressCCtx, reused
#      CCtx) at levels 1, 3, 9 and 19, with each ratio;
#   3. wasm: `clever wasm --direct` vs `clever wasm` (LLVM) in Node, both directions.
# Clever's C and the harnesses: clang -O3 -mcpu=native; libzstd: the Homebrew build
# (/opt/homebrew/lib/libzstd.dylib, prebuilt). Prints the raw lines; BENCHMARKS.md holds the
# tables made from them.
#   bench/run.sh [ROUNDS] [MS] [OUT]
set -euo pipefail
cd "$(dirname "$0")/.."
ROUNDS=${1:-15}
MS=${2:-100}
OUT=${3:-out/bench}
C=tools/clever.sh
mkdir -p "$OUT/frames"
python3 -I bench/corpus.py "$OUT/corpus" "${CLEVERLANG:-../cleverlang}" > "$OUT/corpus.sha256"
CLEVER_TV=strict $C c zstd/zstd.clvr -o "$OUT/zstd.c"
$C header zstd/zstd.clvr -o "$OUT/zstd_clever.h"
CLEVER_TV=strict $C wasm zstd/zstd.clvr --require-noabort -o "$OUT/zstd.llvm.wasm"
CLEVER_TV=strict $C wasm zstd/zstd.clvr --direct --require-noabort -o "$OUT/zstd.direct.wasm"
FLAGS=(-O3 -mcpu=native -w -I "$OUT" -I /opt/homebrew/include -L /opt/homebrew/lib -lzstd)
clang bench/c/dbench.c "$OUT/zstd.c" "${FLAGS[@]}" -o "$OUT/dbench"
clang bench/c/cbench.c "$OUT/zstd.c" "${FLAGS[@]}" -o "$OUT/cbench"
frames=()
for f in "$OUT"/corpus/*; do
  for l in 1 3 9 19; do
    z="$OUT/frames/$(basename "$f").$l.zst"
    /opt/homebrew/bin/zstd -q -f -$l "$f" -o "$z"
    frames+=("$z")
  done
done
echo "== host: $(sysctl -n machdep.cpu.brand_string), load $(uptime | sed 's/.*averages: //')"
echo "== decompression (MB/s of output; ratio clever/libzstd-dctx speed, above 1: Clever faster)"
tools/heavy.sh "$OUT/dbench" "$ROUNDS" "$MS" "${frames[@]}"
echo "== compression"
tools/heavy.sh "$OUT/cbench" "$ROUNDS" "$MS" 1,3,9,19 "$OUT"/corpus/*
echo "== wasm (Node $(node --version))"
work=()
for n in src-1m json-1m bin-1m mixed-4m; do
  work+=("d:$OUT/frames/$n.3.zst" "d:$OUT/frames/$n.19.zst" "c:1:$OUT/corpus/$n" "c:3:$OUT/corpus/$n")
done
tools/heavy.sh node --no-maglev bench/wasm/bench.mjs "$OUT/zstd.direct.wasm" "$OUT/zstd.llvm.wasm" "$ROUNDS" "$MS" "${work[@]}"
echo "== load after: $(uptime | sed 's/.*averages: //')"
