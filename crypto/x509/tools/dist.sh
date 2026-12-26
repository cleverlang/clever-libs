#!/usr/bin/env bash
# out/dist/ (or DIR): the generated C and Wasm, a local build that git ignores, and the header,
# checked in as include/. From src/ by the compiler tools/clever.sh runs:
#   clever_x509.c          `clever c --require-noabort` (one translation unit, no dependencies)
#   clever_x509.h          `clever header` (the exports' prototypes and host obligations)
#   clever_x509.wasm       `clever wasm --direct --require-noabort` (Clever's verified emitter)
#   clever_x509.llvm.wasm  `clever wasm --require-noabort` (through LLVM)
# Strict translation validation throughout. tests/run.sh checks that include/ is current.
#   tools/dist.sh [DIR]
set -euo pipefail
cd "$(dirname "$0")/.."
d=${1:-out/dist}
mkdir -p "$d"
export CLEVER_TV=strict
tools/clever.sh c src/api.clvr --require-noabort -o "$d/clever_x509.c" > /dev/null
tools/clever.sh header src/api.clvr -o "$d/clever_x509.h"
tools/clever.sh wasm src/api.clvr --direct --require-noabort -o "$d/clever_x509.wasm" > /dev/null
tools/clever.sh wasm src/api.clvr --require-noabort -o "$d/clever_x509.llvm.wasm" > /dev/null
# without DIR this is a refresh: the checked-in header follows the sources
[[ $# -gt 0 ]] || { mkdir -p include && cp "$d/clever_x509.h" include/; }
echo "dist: $(wc -c < "$d/clever_x509.c" | tr -d ' ') bytes of C, $(wc -c < "$d/clever_x509.wasm" | tr -d ' ') bytes of wasm (direct), $(wc -c < "$d/clever_x509.llvm.wasm" | tr -d ' ') (LLVM)"
