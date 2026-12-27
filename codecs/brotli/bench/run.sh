#!/usr/bin/env bash
# The benchmarks of BENCHMARKS.md, under the host lock (tools/heavy.sh):
#   1. native: out/dist/clever_brotli.c (clang -O3 -mcpu=native) against Homebrew libbrotlidec,
#      decoding libbrotlienc's streams at qualities 1, 5, 11 (bench/c/dbench.c)
#   2. Node (V8) wasm: ../bench-clevertools/bench-brotli.mjs (decode and encode against
#      brotli-wasm and the 'brotli' npm package), which also writes its brotli.md
#   bench/run.sh [FILE...]       (default: the bench-clevertools data files)
set -euo pipefail
cd "$(dirname "$0")/.."
BR=${BROTLI_PREFIX:-/opt/homebrew/opt/brotli}
BENCH=${BENCH_DIR:-$PWD/../bench-clevertools}
OUT=out/bench
mkdir -p "$OUT"
files=("$@")
[[ ${#files[@]} -gt 0 ]] || files=("$BENCH/data/big4m.txt" "$BENCH/data/text-c.txt" "$BENCH/data/data.json")
tools/dist.sh out/dist > /dev/null
clang -O3 -mcpu=native -w bench/c/dbench.c out/dist/clever_brotli.c -I include -I "$BR/include" -L "$BR/lib" \
  -lbrotlienc -lbrotlidec -lbrotlicommon -o "$OUT/dbench"
tools/heavy.sh "$OUT/dbench" "${files[@]}"
tools/heavy.sh bash -c "cd $(printf '%q' "$BENCH") && node bench-brotli.mjs"
