#!/usr/bin/env bash
# dist/: the drop-in files, made from the exports in src/abi.clvr (tools/engine_pkg.sh):
#   clever_csv.c           `clever c`: one translation unit, no dependencies
#   clever_csv.h           `clever header`: the prototypes of the exports
#   clever_csv.wasm        `clever wasm --direct`: Clever's own emitter, no SIMD, no imports
#   clever_csv.simd.wasm   `clever wasm`: through LLVM, SIMD128, no imports
# Every function must be free of aborts (`--require-noabort`).
#   tools/dist.sh [DIR]
set -euo pipefail
cd "$(dirname "$0")/.."
clever=${CLEVER_BIN:-clever}
d=${1:-dist}
mkdir -p "$d"
pkg=$(tools/engine_pkg.sh "out/engine-dist")
export CLEVER_TV=strict
"$clever" c "$pkg/src/abi.clvr" --require-noabort -o "$d/clever_csv.c" > /dev/null & a=$!
"$clever" header "$pkg/src/abi.clvr" -o "$d/clever_csv.h" & b=$!
"$clever" wasm "$pkg/src/abi.clvr" --require-noabort --direct -o "$d/clever_csv.wasm" > /dev/null & c=$!
# LLVM's own vectorizers undo the 16-lane masks (see formats/json/tools/build_wasm.sh)
CLEVER_WASM_CFLAGS="-O3 -fno-slp-vectorize -fno-vectorize" \
  "$clever" wasm "$pkg/src/abi.clvr" --require-noabort -o "$d/clever_csv.simd.wasm" > /dev/null & e=$!
for p in $a $b $c $e; do wait "$p"; done
wc -c "$d"/clever_csv.*
