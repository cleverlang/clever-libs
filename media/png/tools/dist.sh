#!/usr/bin/env bash
# dist/: the drop-in files, regenerated from src/ by the compiler tools/clever.sh runs:
#   clever_png.c      `clever c --require-noabort` (one translation unit, no dependencies)
#   clever_png.h      `clever header` (the exports' prototypes and host obligations)
#   clever_png.wasm   `clever wasm --direct` (Clever's verified Wasm 2.0 emitter)
# Strict translation validation throughout. tests/run.sh checks they are current.
#   tools/dist.sh [DIR]
set -euo pipefail
cd "$(dirname "$0")/.."
d=${1:-dist}
mkdir -p "$d"
CLEVER_TV=strict tools/clever.sh c src/api.clvr --require-noabort -o "$d/clever_png.c" > /dev/null
CLEVER_TV=strict tools/clever.sh header src/api.clvr -o "$d/clever_png.h"
CLEVER_TV=strict tools/clever.sh wasm src/api.clvr --direct --require-noabort -o "$d/clever_png.wasm"
echo "dist: $(wc -c < "$d/clever_png.c" | tr -d ' ') bytes of C, $(wc -c < "$d/clever_png.wasm" | tr -d ' ') bytes of wasm"
