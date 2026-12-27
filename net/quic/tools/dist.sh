#!/usr/bin/env bash
# out/dist/ (or DIR): the generated C and Wasm, a local build that git ignores, and the header,
# checked in as include/. From src/ under strict translation validation:
#   clever_quic.c      `clever c --freestanding --require-noabort` (one translation unit, no dependencies)
#   clever_quic.h      `clever header`
#   clever_quic.wasm   `clever wasm --require-noabort` (the LLVM SIMD128 route: 0 imports, 0
#                      `unreachable`)
#   tools/dist.sh [DIR]
set -euo pipefail
cd "$(dirname "$0")/.."
d=${1:-out/dist}
mkdir -p "$d"
export CLEVER_TV=strict
tools/clever.sh c src/api.clvr --freestanding --require-noabort -o "$d/clever_quic.c" > /dev/null
tools/clever.sh header src/api.clvr -o "$d/clever_quic.h"
CLEVER_WASM_CFLAGS="-O3 -Wl,-z,stack-size=262144" \
  tools/clever.sh wasm src/api.clvr --require-noabort -o "$d/clever_quic.wasm" > /dev/null
# without DIR this is a refresh: the checked-in header follows the sources
[[ $# -gt 0 ]] || { mkdir -p include && cp "$d/clever_quic.h" include/; }
echo "dist: $(wc -c < "$d/clever_quic.c" | tr -d ' ') B of C, $(wc -c < "$d/clever_quic.wasm" | tr -d ' ') B of wasm"
