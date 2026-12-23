#!/usr/bin/env bash
# dist/: drop-in C, header, direct Wasm, and LLVM Wasm artifacts regenerated from src/.
set -euo pipefail
cd "$(dirname "$0")/.."
d=${1:-dist}
mkdir -p "$d"
export CLEVER_TV=strict
tools/clever.sh c src/api.clvr --require-noabort -o "$d/clever_auth.c" > /dev/null
tools/clever.sh header src/api.clvr -o "$d/clever_auth.h"
# Wasm: the same sources with SHA256_VECTOR = false (src/tuning.clvr)
w=out/wasm-src
rm -rf "$w"; mkdir -p "$w"; cp -R src "$w/src"
sed -i.bak 's/^const SHA256_VECTOR: Bool = true$/const SHA256_VECTOR: Bool = false/' "$w/src/tuning.clvr"
rm "$w/src/tuning.clvr.bak"
grep -qx 'const SHA256_VECTOR: Bool = false' "$w/src/tuning.clvr"
tools/clever.sh secrets "$w/src/api.clvr" > /dev/null
tools/clever.sh wasm "$w/src/api.clvr" --direct --require-noabort -o "$d/clever_auth.wasm" > /dev/null
CLEVER_WASM_CFLAGS="-O3 -Wl,-z,stack-size=262144" \
  tools/clever.sh wasm "$w/src/api.clvr" --require-noabort -o "$d/clever_auth.llvm.wasm" > /dev/null
echo "dist: $(wc -c < "$d/clever_auth.c" | tr -d ' ') B C, $(wc -c < "$d/clever_auth.wasm" | tr -d ' ') B direct wasm, $(wc -c < "$d/clever_auth.llvm.wasm" | tr -d ' ') B llvm wasm"
