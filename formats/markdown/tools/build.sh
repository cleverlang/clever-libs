#!/usr/bin/env bash
# Quick build into out/: C (+ header), the mdcat driver, the LLVM and --direct wasm.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="/opt/homebrew/opt/llvm/bin:$PATH"
C=tools/clever.sh
mkdir -p out
$C c src/api.clvr --require-noabort -o out/md.c > out/build.log 2>&1 || { cat out/build.log; exit 1; }
$C header src/api.clvr -o out/md.h
clang -O2 -w -I out tests/c/mdcat.c out/md.c -o out/mdcat
CLEVER_WASM_CFLAGS="${CLEVER_WASM_CFLAGS:--O3 -msimd128}" $C wasm src/api.clvr --require-noabort -o out/md.llvm.wasm > out/build.log 2>&1 || { cat out/build.log; exit 1; }
$C wasm src/api.clvr --require-noabort --direct -o out/md.direct.wasm > out/build.log 2>&1 || { cat out/build.log; exit 1; }
