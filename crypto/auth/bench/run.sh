#!/usr/bin/env bash
# Reproducible 11-round paired native & WebAssembly benchmarks under tools/heavy.sh.
set -euo pipefail
cd "$(dirname "$0")/.."

ROUNDS=${1:-11}
OSSL_PREFIX=${OSSL_PREFIX:-/opt/homebrew/opt/openssl@4}
mkdir -p out/bench bench/results

tools/heavy.sh bash -c "
  set -euo pipefail
  (cd bench/rust && cargo build --release --quiet)
  clang -O3 -mcpu=native -w \
    -I dist -I bench/rust -I $OSSL_PREFIX/include \
    bench/c/bench_auth.c dist/clever_auth.c bench/rust/target/release/librust_auth.a \
    -L$OSSL_PREFIX/lib -lcrypto -Wl,-rpath,$OSSL_PREFIX/lib \
    -o out/bench/bench_auth
  out/bench/bench_auth $ROUNDS | tee bench/results/native-${ROUNDS}r.txt
  echo
  node --no-maglev bench/wasm/bench_wasm.mjs dist/clever_auth.wasm dist/clever_auth.llvm.wasm $ROUNDS | tee bench/results/wasm-${ROUNDS}r.txt
"
