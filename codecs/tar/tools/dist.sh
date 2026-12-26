#!/usr/bin/env bash
# out/dist/ (or DIR, a local build that git ignores; the header is checked in as include/): drop-in C & WebAssembly artifacts regenerated under CLEVER_TV=strict:
#   clever_tar.c          `clever c --require-noabort`
#   clever_tar.h          `clever header` + src/abi.h
#   clever_tar.wasm       `clever wasm --direct --require-noabort`
#   clever_tar.llvm.wasm  `clever wasm --require-noabort` (LLVM SIMD128)
set -euo pipefail
cd "$(dirname "$0")/.."
d=${1:-out/dist}
mkdir -p "$d"
export CLEVER_TV=strict
pids=()
tools/clever.sh c src/api.clvr --require-noabort -o "$d/clever_tar.c" > /dev/null & pids+=($!)
{ tools/clever.sh header src/api.clvr -o "$d/clever_tar.h.tmp"
  cat "$d/clever_tar.h.tmp" src/abi.h > "$d/clever_tar.h"
  rm -f "$d/clever_tar.h.tmp"; } & pids+=($!)
tools/clever.sh wasm src/api.clvr --direct --require-noabort -o "$d/clever_tar.wasm" > /dev/null & pids+=($!)
CLEVER_WASM_CFLAGS="-O3 -Wl,-z,stack-size=262144" \
  tools/clever.sh wasm src/api.clvr --require-noabort -o "$d/clever_tar.llvm.wasm" > /dev/null & pids+=($!)
for p in "${pids[@]}"; do wait "$p"; done
# without DIR this is a refresh: the checked-in header follows the sources
[[ $# -gt 0 ]] || { mkdir -p include && cp "$d/clever_tar.h" include/; }
echo "dist: $(wc -c < "$d/clever_tar.c" | tr -d ' ') B C, $(wc -c < "$d/clever_tar.wasm" | tr -d ' ') B direct wasm, $(wc -c < "$d/clever_tar.llvm.wasm" | tr -d ' ') B llvm wasm"
