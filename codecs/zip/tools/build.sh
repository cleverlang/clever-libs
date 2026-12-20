#!/usr/bin/env bash
# Development build: out/zip.c, out/clever_zip.h, out/zipcli, out/dbench (no proofs);
# --wasm: out/zip.llvm.wasm too.
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
mkdir -p out
log=$(tools/clever.sh c src/api.clvr --require-noabort -o out/zip.c 2>&1) || { echo "$log" | grep -v ': proven'; exit 1; }
tools/clever.sh header src/api.clvr -o out/clever_zip.h
clang -O2 -w -I out tests/c/zipcli.c out/zip.c -o out/zipcli
clang -O2 -w -I out bench/c/dbench.c out/zip.c -o out/dbench
if [[ ${1:-} == --wasm ]]; then
  log=$(CLEVER_WASM_CFLAGS="-O3 -msimd128" tools/clever.sh wasm src/api.clvr --via-c --require-noabort -o out/zip.llvm.wasm 2>&1) || { echo "$log" | grep -v ': proven'; exit 1; }
fi
