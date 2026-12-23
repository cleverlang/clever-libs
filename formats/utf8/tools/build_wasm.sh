#!/usr/bin/env bash
# out/wasm/clever_utf8.wasm (`clever wasm --direct`, Clever's verified emitter, SIMD128
# kept) and out/wasm/clever_utf8.llvm.wasm (`clever wasm`, the LLVM route, -msimd128), with
# strict translation validation. Each must pass wasm-validate and keep v128 code.
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
mkdir -p out/wasm
api=$(tools/target_src.sh wasm)
tools/clever.sh wasm "$api" --direct -o out/wasm/clever_utf8.wasm
tools/clever.sh wasm "$api" -o out/wasm/clever_utf8.llvm.wasm
for w in out/wasm/clever_utf8.wasm out/wasm/clever_utf8.llvm.wasm; do
  wasm-validate --enable-all "$w"
  n=$(wasm2wat --enable-all "$w" | grep -cE 'i8x16\.swizzle' || true)
  [[ $n -gt 0 ]] || { echo "$w: no i8x16.swizzle (the vectors were scalarized)"; exit 1; }
  echo "$w: $(wc -c < "$w" | tr -d ' ') bytes, $n swizzles"
done
