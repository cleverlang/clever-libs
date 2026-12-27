#!/usr/bin/env bash
# out/dist/ (or DIR): the generated C and Wasm, a local build that git ignores, and the header,
# checked in as include/. From src/ by the compiler tools/clever.sh runs:
#   clever_yaml.c            `clever c --require-noabort` (one translation unit, no dependencies)
#   clever_yaml.h            `clever header` (the exports' prototypes)
#   clever_yaml.wasm         `clever wasm --via-c` (the LLVM route: clang -O3 -msimd128 of
#                            /opt/homebrew/opt/llvm, or $CLEVER_CC), no imports: the fast one
#   clever_yaml.direct.wasm  `clever wasm --direct` (Clever's own verified emitter), no imports
# The JavaScript wrapper over either module is js/clever_yaml.mjs.
# Strict translation validation throughout; every @noabort obligation required.
#   tools/dist.sh [DIR]
set -euo pipefail
cd "$(dirname "$0")/.."
d=${1:-out/dist}
mkdir -p "$d"
export CLEVER_TV=strict
export CLEVER_CC=${CLEVER_CC:-/opt/homebrew/opt/llvm/bin/clang}
tools/clever.sh c src/yaml.clvr --require-noabort -o "$d/clever_yaml.c" > /dev/null
tools/clever.sh header src/yaml.clvr -o "$d/clever_yaml.h"
CLEVER_WASM_CFLAGS="-O3 -msimd128" tools/clever.sh wasm src/yaml.clvr --require-noabort --via-c -o "$d/clever_yaml.wasm" > /dev/null
tools/clever.sh wasm src/yaml.clvr --require-noabort --direct -o "$d/clever_yaml.direct.wasm" > /dev/null
# without DIR this is a refresh: the checked-in header follows the sources
[[ $# -gt 0 ]] || { mkdir -p include && cp "$d/clever_yaml.h" include/; }
echo "dist: $(wc -c < "$d/clever_yaml.c" | tr -d ' ') bytes of C, $(wc -c < "$d/clever_yaml.wasm" | tr -d ' ') + $(wc -c < "$d/clever_yaml.direct.wasm" | tr -d ' ') bytes of wasm"
