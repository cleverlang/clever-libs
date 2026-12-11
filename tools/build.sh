#!/usr/bin/env bash
# Development build: out/zip.c, out/clever_zip.h, out/zipcli, out/dbench (no proofs).
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
mkdir -p out
tools/clever.sh c src/api.clvr --require-noabort -o out/zip.c | grep -v ': proven' || true
tools/clever.sh header src/api.clvr -o out/clever_zip.h
clang -O2 -w -I out tests/c/zipcli.c out/zip.c -o out/zipcli
clang -O2 -w -I out bench/c/dbench.c out/zip.c -o out/dbench
if [[ ${1:-} == --wasm ]]; then
  CLEVER_WASM_CFLAGS="-O3 -msimd128" tools/clever.sh wasm src/api.clvr --via-c --require-noabort -o out/zip.llvm.wasm | grep -v ': proven' || true
fi
