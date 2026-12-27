#!/usr/bin/env bash
# out/dist/ (or DIR): the generated C and Wasm, a local build that git ignores, and the header,
# checked in as include/. From src/ by the compiler tools/clever.sh runs:
#   clever_markdown.c          `clever c --require-noabort` (one translation unit, no dependencies)
#   clever_markdown.h          `clever header` (the exports' prototypes)
#   clever_markdown.wasm       `clever wasm --direct` (Clever's verified emitter, no imports)
#   clever_markdown.simd.wasm  `clever wasm` (the LLVM route: clang -O3 -msimd128, no imports)
# The JavaScript wrapper over either module is js/clever-markdown.mjs.
# Strict translation validation throughout; every @noabort obligation required.
#   tools/dist.sh [DIR]
set -euo pipefail
cd "$(dirname "$0")/.."
d=${1:-out/dist}
mkdir -p "$d"
export CLEVER_TV=strict
export PATH="/opt/homebrew/opt/llvm/bin:$PATH"
tools/clever.sh c src/api.clvr --require-noabort -o "$d/clever_markdown.c" > /dev/null
tools/clever.sh header src/api.clvr -o "$d/clever_markdown.h"
tools/clever.sh wasm src/api.clvr --require-noabort --direct -o "$d/clever_markdown.wasm" > /dev/null
CLEVER_WASM_CFLAGS="-O3 -msimd128" tools/clever.sh wasm src/api.clvr --require-noabort -o "$d/clever_markdown.simd.wasm" > /dev/null
# without DIR this is a refresh: the checked-in header follows the sources
[[ $# -gt 0 ]] || { mkdir -p include && cp "$d/clever_markdown.h" include/; }
echo "dist: $(wc -c < "$d/clever_markdown.c" | tr -d ' ') bytes of C, $(wc -c < "$d/clever_markdown.wasm" | tr -d ' ') + $(wc -c < "$d/clever_markdown.simd.wasm" | tr -d ' ') bytes of wasm"
