#!/usr/bin/env bash
# Everything a program in another language needs, made from the exports in src/abi.clvr
# (tools/engine_pkg.sh). Nothing of it is in git but the header, in include/:
#   libclever_csv.a, .dylib or .so, clever_csv.h, ffi.rs     tools/native.sh: direct LLVM, no C
#   clever_csv.wasm        `clever wasm --direct`: Clever's own emitter, no SIMD, no imports
#   clever_csv.simd.wasm   `clever wasm`: through LLVM, SIMD128, no imports
# Every function must be free of aborts (`--require-noabort`).
#   tools/dist.sh [DIR]    default out/dist
set -euo pipefail
cd "$(dirname "$0")/.."
clever=${CLEVER_BIN:-clever}
d=${1:-out/dist}
mkdir -p "$d" out
work=$(mktemp -d out/dist-work.XXXXXX)
trap 'rm -rf "$work"' EXIT
pkg=$(tools/engine_pkg.sh "$work/engine")
export CLEVER_TV=strict
tools/native.sh "$d" & a=$!
"$clever" wasm "$pkg/src/abi.clvr" --require-noabort --direct -o "$d/clever_csv.wasm" > /dev/null & b=$!
# LLVM's own vectorizers undo the 16-lane masks (see formats/json/tools/build_wasm.sh)
CLEVER_WASM_CFLAGS="-O3 -fno-slp-vectorize -fno-vectorize" \
  "$clever" wasm "$pkg/src/abi.clvr" --require-noabort -o "$d/clever_csv.simd.wasm" > /dev/null & c=$!
for p in $a $b $c; do wait "$p"; done
wc -c "$d"/*clever_csv.*
