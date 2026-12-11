#!/usr/bin/env bash
# dist/: the drop-in files, regenerated from src/ by the compiler tools/clever.sh runs:
#   clever_brotli.c          `clever c --require-noabort` (one translation unit, no dependencies)
#   clever_brotli.h          `clever header` (the exports' prototypes and host obligations)
#   clever_brotli.wasm       `clever wasm --direct` (Clever's verified Wasm 2.0 emitter)
#   clever_brotli.llvm.wasm  `clever wasm` (the LLVM route: clang -O3 -msimd128); needs
#                            clang from /opt/homebrew/opt/llvm/bin (or LLVM_BIN)
# Strict translation validation throughout. tests/run.sh checks they are current.
#   tools/dist.sh [DIR]
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="${LLVM_BIN:-/opt/homebrew/opt/llvm/bin}:$PATH"
d=${1:-dist}
mkdir -p "$d"
CLEVER_TV=strict tools/clever.sh c src/api.clvr --require-noabort -o "$d/clever_brotli.c" > /dev/null
CLEVER_TV=strict tools/clever.sh header src/api.clvr -o "$d/clever_brotli.h"
CLEVER_TV=strict tools/clever.sh wasm src/api.clvr --direct --require-noabort -o "$d/clever_brotli.wasm" > /dev/null
CLEVER_TV=strict tools/clever.sh wasm src/api.clvr --require-noabort -o "$d/clever_brotli.llvm.wasm" > /dev/null
echo "dist: $(wc -c < "$d/clever_brotli.c" | tr -d ' ') bytes of C, $(wc -c < "$d/clever_brotli.wasm" | tr -d ' ') + $(wc -c < "$d/clever_brotli.llvm.wasm" | tr -d ' ') bytes of wasm"
