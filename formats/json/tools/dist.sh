#!/usr/bin/env bash
# out/dist/ (or DIR): the generated C and Wasm, a local build that git ignores, and the header,
# checked in as include/. From json/ by the compiler tools/clever.sh runs:
#   clever_json.c          `clever c --require-noabort` (one translation unit, no dependencies)
#   clever_json.h          `clever header` (the exports' prototypes)
#   clever_json.wasm       `clever wasm --direct` (Clever's verified emitter, no imports)
#   clever_json.simd.wasm  `clever wasm` (the LLVM route, SIMD128, no imports) of the wasm
#                          package (tools/wasm_pkg.sh), with tools/build_wasm.sh's clang flags
# Strict translation validation throughout; every @noabort obligation required.
#   tools/dist.sh [DIR]
set -euo pipefail
cd "$(dirname "$0")/.."
d=${1:-out/dist}
mkdir -p "$d"
export CLEVER_TV=strict
tools/clever.sh c src/json.clvr --require-noabort -o "$d/clever_json.c" > /dev/null
tools/clever.sh header src/json.clvr -o "$d/clever_json.h"
tools/clever.sh wasm src/json.clvr --require-noabort --direct -o "$d/clever_json.wasm" > /dev/null
pkg=$(tools/wasm_pkg.sh)
CLEVER_WASM_CFLAGS="-O3 -fno-slp-vectorize -fno-vectorize" \
  tools/clever.sh wasm "$pkg" --require-noabort -o "$d/clever_json.simd.wasm" > /dev/null
# without DIR this is a refresh: the checked-in header follows the sources
[[ $# -gt 0 ]] || { mkdir -p include && cp "$d/clever_json.h" include/; }
echo "dist: $(wc -c < "$d/clever_json.c" | tr -d ' ') bytes of C, $(wc -c < "$d/clever_json.wasm" | tr -d ' ') + $(wc -c < "$d/clever_json.simd.wasm" | tr -d ' ') bytes of wasm"
