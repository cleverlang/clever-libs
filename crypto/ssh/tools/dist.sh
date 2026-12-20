#!/usr/bin/env bash
# dist/: the drop-in files, regenerated from src/ under strict translation validation:
#   clever_ssh.c      `clever c --require-noabort` (one translation unit, no dependencies)
#   clever_ssh.h      `clever header`
#   clever_ssh.wasm   `clever wasm --require-noabort` (the LLVM SIMD128 route: 0 imports, 0
#                    `unreachable`; the direct emitter keeps a stack guard per function and
#                    dead code after `return`, so it is gated separately: tests/run.sh)
#   tools/dist.sh [DIR]
set -euo pipefail
cd "$(dirname "$0")/.."
d=${1:-dist}
mkdir -p "$d"
export CLEVER_TV=strict
tools/clever.sh c src/api.clvr --require-noabort -o "$d/clever_ssh.c" > /dev/null
tools/clever.sh header src/api.clvr -o "$d/clever_ssh.h"
CLEVER_WASM_CFLAGS="-O3 -Wl,-z,stack-size=262144" \
  tools/clever.sh wasm src/api.clvr --require-noabort -o "$d/clever_ssh.wasm" > /dev/null
echo "dist: $(wc -c < "$d/clever_ssh.c" | tr -d ' ') B of C, $(wc -c < "$d/clever_ssh.wasm" | tr -d ' ') B of wasm"
