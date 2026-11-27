#!/usr/bin/env bash
# dist/: the drop-in files, regenerated from zstd/ by the compiler tools/clever.sh runs:
#   clever_zstd.c      `clever c --require-noabort` (one translation unit, no dependencies)
#   clever_zstd.h      `clever header` (the exports' prototypes and host obligations)
#   clever_zstd.wasm   `clever wasm --direct` (Clever's verified Wasm 2.0 emitter)
# Strict translation validation throughout. tests/run.sh tests the committed C file.
#   tools/dist.sh [DIR]
set -euo pipefail
cd "$(dirname "$0")/.."
d=${1:-dist}
mkdir -p "$d"
CLEVER_TV=strict tools/clever.sh c zstd/zstd.clvr --require-noabort -o "$d/clever_zstd.c" > /dev/null
CLEVER_TV=strict tools/clever.sh header zstd/zstd.clvr -o "$d/clever_zstd.h"
CLEVER_TV=strict tools/clever.sh wasm zstd/zstd.clvr --direct --require-noabort -o "$d/clever_zstd.wasm"
echo "dist: $(wc -c < "$d/clever_zstd.c" | tr -d ' ') bytes of C, $(wc -c < "$d/clever_zstd.wasm" | tr -d ' ') bytes of wasm"
