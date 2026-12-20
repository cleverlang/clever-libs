#!/usr/bin/env bash
# Reproducible paired head-to-head native & WebAssembly benchmarks under tools/heavy.sh.
set -euo pipefail
cd "$(dirname "$0")/.."

ROUNDS=${1:-11}
LA_PREFIX=${LA_PREFIX:-/opt/homebrew/opt/libarchive}
mkdir -p out/bench bench/results

tools/heavy.sh bash -c "
  set -euo pipefail
  clang -O3 -mcpu=native -w \
    -I dist -I bench/rust -I $LA_PREFIX/include \
    bench/c/bench_tar.c dist/clever_tar.c bench/rust/target/release/librust_tar.a \
    -L$LA_PREFIX/lib -larchive -Wl,-rpath,$LA_PREFIX/lib \
    -o out/bench/bench_tar
  out/bench/bench_tar $ROUNDS | tee bench/results/native-${ROUNDS}r.txt
  echo
  node --no-maglev bench/wasm/bench_wasm.mjs dist/clever_tar.wasm dist/clever_tar.llvm.wasm $ROUNDS | tee bench/results/wasm-${ROUNDS}r.txt
"
