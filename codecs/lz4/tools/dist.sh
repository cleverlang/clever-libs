#!/usr/bin/env bash
# out/dist/ (or DIR): the generated C and Wasm, a local build that git ignores, and the header,
# checked in as include/. From src/ by the compiler tools/clever.sh runs:
#   clever_lz4.c      `clever c --require-noabort` (one translation unit, no dependencies)
#   clever_lz4.h      `clever header` (the exports' prototypes and host obligations)
#   clever_lz4.wasm   `clever wasm --direct` (Clever's verified Wasm 2.0 emitter)
# Strict translation validation throughout. tests/run.sh checks that include/ is current.
#   tools/dist.sh [DIR]
set -euo pipefail
cd "$(dirname "$0")/.."
d=${1:-out/dist}
mkdir -p "$d"
CLEVER_TV=strict tools/clever.sh c src/api.clvr --require-noabort -o "$d/clever_lz4.c" > /dev/null
CLEVER_TV=strict tools/clever.sh header src/api.clvr -o "$d/clever_lz4.h"
CLEVER_TV=strict tools/clever.sh wasm src/api.clvr --require-noabort --direct -o "$d/clever_lz4.wasm"
# without DIR this is a refresh: the checked-in header follows the sources
[[ $# -gt 0 ]] || { mkdir -p include && cp "$d/clever_lz4.h" include/; }
echo "dist: $(wc -c < "$d/clever_lz4.c" | tr -d ' ') bytes of C, $(wc -c < "$d/clever_lz4.wasm" | tr -d ' ') bytes of wasm"
