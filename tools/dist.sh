#!/usr/bin/env bash
# dist/: the drop-in files, regenerated from src/ by the compiler tools/clever.sh runs:
#   clever_http.c      `clever c --require-noabort` (one translation unit, no dependencies)
#   clever_http.h      `clever header` (the exports' prototypes and host obligations), then
#                      src/abi.h (the layouts of the info words, field spans and flags)
#   clever_http.wasm   `clever wasm --direct --require-noabort` (Clever's verified Wasm 2.0
#                      emitter, no imports)
# Strict translation validation throughout. tests/run.sh checks that dist/ is current.
#   tools/dist.sh [DIR]
set -euo pipefail
cd "$(dirname "$0")/.."
d=${1:-dist}
mkdir -p "$d"
export CLEVER_TV=strict
tools/clever.sh c src/api.clvr --require-noabort -o "$d/clever_http.c" > /dev/null
tools/clever.sh header src/api.clvr -o "$d/clever_http.h.tmp"
cat "$d/clever_http.h.tmp" src/abi.h > "$d/clever_http.h"
rm -f "$d/clever_http.h.tmp"
tools/clever.sh wasm src/api.clvr --require-noabort --direct -o "$d/clever_http.wasm" > /dev/null
echo "dist: $(wc -c < "$d/clever_http.c" | tr -d ' ') bytes of C, $(wc -c < "$d/clever_http.wasm" | tr -d ' ') bytes of wasm"
