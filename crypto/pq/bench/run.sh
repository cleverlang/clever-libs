#!/usr/bin/env bash
# Reproducible paired head-to-head native & WebAssembly benchmarks under tools/heavy.sh.
set -euo pipefail
cd "$(dirname "$0")/.."

ROUNDS=${1:-11}
OSSL_PREFIX=${OSSL_PREFIX:-/opt/homebrew/opt/openssl@4}
OQS_PREFIX=${OQS_PREFIX:-/opt/homebrew/opt/liboqs}
mkdir -p out/bench bench/results

tools/heavy.sh bash -euo pipefail -c "
  clang -O3 -mcpu=native -w \
    -I dist -I bench/rust -I $OSSL_PREFIX/include -I $OQS_PREFIX/include \
    bench/c/bench_pq.c dist/clever_pq.c bench/rust/target/release/librust_pq.a \
    -L$OSSL_PREFIX/lib -lcrypto -L$OQS_PREFIX/lib -loqs \
    -Wl,-rpath,$OSSL_PREFIX/lib -Wl,-rpath,$OQS_PREFIX/lib \
    -o out/bench/bench_pq
  out/bench/bench_pq $ROUNDS | tee bench/results/native-r3-${ROUNDS}r.txt
  echo
  node --no-maglev bench/wasm/bench_wasm.mjs dist/clever_pq.wasm dist/clever_pq.llvm.wasm $ROUNDS | tee bench/results/wasm-r3-${ROUNDS}r.txt
"
