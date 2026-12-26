#!/usr/bin/env bash
# out/dist/ (or DIR): the generated C and Wasm, a local build that git ignores, and the header,
# checked in as include/. From src/ by the compiler tools/clever.sh runs:
#   clever_pdf.c            `clever c --require-noabort` (one translation unit, no dependencies)
#   clever_pdf.h            `clever header` (the exports' prototypes and host obligations)
#   clever_pdf.wasm         `clever wasm` LLVM route (C through clang -O3 -msimd128, from
#                           /opt/homebrew/opt/llvm/bin): the fast build, the one to ship
#   clever_pdf.direct.wasm  `clever wasm --direct` (Clever's verified Wasm 2.0 emitter)
# tests/run.sh checks that include/ is current.
#   tools/dist.sh [DIR]
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="/opt/homebrew/opt/llvm/bin:$PATH"
d=${1:-out/dist}
mkdir -p "$d"
tools/clever.sh c src/api.clvr --require-noabort -o "$d/clever_pdf.c" > /dev/null
tools/clever.sh header src/api.clvr -o "$d/clever_pdf.h"
CLEVER_WASM_CFLAGS="-O3 -msimd128" tools/clever.sh wasm src/api.clvr --require-noabort -o "$d/clever_pdf.wasm" > /dev/null
tools/clever.sh wasm src/api.clvr --direct --require-noabort -o "$d/clever_pdf.direct.wasm" > /dev/null
# without DIR this is a refresh: the checked-in header follows the sources
[[ $# -gt 0 ]] || { mkdir -p include && cp "$d/clever_pdf.h" include/; }
echo "dist: $(wc -c < "$d/clever_pdf.c" | tr -d ' ') bytes of C, $(wc -c < "$d/clever_pdf.wasm" | tr -d ' ') bytes of LLVM wasm, $(wc -c < "$d/clever_pdf.direct.wasm" | tr -d ' ') bytes of direct wasm"
