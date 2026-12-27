#!/usr/bin/env bash
# out/dist/ (or DIR): the generated C and Wasm, a local build that git ignores, and the header,
# checked in as include/. From src/ by the compiler tools/clever.sh runs:
#   clever_jpeg.c            `clever c --require-noabort` (one translation unit, no dependencies)
#   clever_jpeg.h            `clever header` (the exports' prototypes and host obligations)
#   clever_jpeg.wasm         `clever wasm` (through LLVM, SIMD128)
#   clever_jpeg.direct.wasm  `clever wasm --direct` (Clever's verified Wasm 2.0 emitter, scalar)
# Strict translation validation throughout. tests/run.sh checks that include/ is current.
#   tools/dist.sh [DIR]
set -euo pipefail
cd "$(dirname "$0")/.."
d=${1:-out/dist}
mkdir -p "$d"
CLEVER_TV=strict tools/clever.sh c src/api.clvr --require-noabort -o "$d/clever_jpeg.c" > /dev/null
CLEVER_TV=strict tools/clever.sh header src/api.clvr -o "$d/clever_jpeg.h"
CLEVER_TV=strict tools/clever.sh wasm src/api.clvr --require-noabort -o "$d/clever_jpeg.wasm" > /dev/null
CLEVER_TV=strict tools/clever.sh wasm src/api.clvr --direct --require-noabort -o "$d/clever_jpeg.direct.wasm" > /dev/null
# without DIR this is a refresh: the checked-in header follows the sources
[[ $# -gt 0 ]] || { mkdir -p include && cp "$d/clever_jpeg.h" include/; }
echo "dist: $(wc -c < "$d/clever_jpeg.c" | tr -d ' ') bytes of C, $(wc -c < "$d/clever_jpeg.wasm" | tr -d ' ') and $(wc -c < "$d/clever_jpeg.direct.wasm" | tr -d ' ') bytes of wasm"
