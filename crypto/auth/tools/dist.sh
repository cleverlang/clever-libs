#!/usr/bin/env bash
# out/dist/ (or DIR, a local build that git ignores; the header is checked in as include/): drop-in C, header, direct Wasm, and LLVM Wasm artifacts regenerated from src/.
set -euo pipefail
cd "$(dirname "$0")/.."
d=${1:-out/dist}
mkdir -p "$d"
export CLEVER_TV=strict
tools/clever.sh c src/api.clvr --require-noabort -o "$d/clever_auth.c" > /dev/null
tools/clever.sh header src/api.clvr -o "$d/clever_auth.h"
# Wasm: the same sources with VECTOR_PATHS = false (src/tuning.clvr)
w=out/wasm-src
rm -rf "$w"; mkdir -p "$w"; cp -R src "$w/src"
sed -i.bak 's/^const VECTOR_PATHS: Bool = true$/const VECTOR_PATHS: Bool = false/' "$w/src/tuning.clvr"
rm "$w/src/tuning.clvr.bak"
grep -qx 'const VECTOR_PATHS: Bool = false' "$w/src/tuning.clvr"
tools/clever.sh secrets "$w/src/api.clvr" > /dev/null
tools/clever.sh wasm "$w/src/api.clvr" --direct --require-noabort -o "$d/clever_auth.wasm" > /dev/null
CLEVER_WASM_CFLAGS="-O3 -Wl,-z,stack-size=262144" \
  tools/clever.sh wasm "$w/src/api.clvr" --require-noabort -o "$d/clever_auth.llvm.wasm" > /dev/null
# without DIR this is a refresh: the checked-in header follows the sources
[[ $# -gt 0 ]] || { mkdir -p include && cp "$d/clever_auth.h" include/; }
echo "dist: $(wc -c < "$d/clever_auth.c" | tr -d ' ') B C, $(wc -c < "$d/clever_auth.wasm" | tr -d ' ') B direct wasm, $(wc -c < "$d/clever_auth.llvm.wasm" | tr -d ' ') B llvm wasm"
