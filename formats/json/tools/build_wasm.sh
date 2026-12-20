#!/usr/bin/env bash
# Builds the two wasm modules, both with every @noabort obligation required:
#   out/wasm/clever_json.wasm         `clever wasm`, the LLVM route (SIMD128), of the wasm
#                                     package (tools/wasm_pkg.sh: json/ with wasm/'s files)
#   out/wasm/clever_json.direct.wasm  `clever wasm --direct`, Clever's own emitter, of json/
# (--direct scalarizes vectors, so wasm/'s extra compares only slow it down).
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=${CLEVER_TV:-strict}
# the LLVM route's clang flags (they replace its default -O3): LLVM's vectorizers merge the
# 16-lane bitmasks of one 64-byte block into a 64-lane one that wasm32 lowers lane by lane
# (64 i8x16.extract_lane_u for a mask instead of 4 i8x16.bitmask)
export CLEVER_WASM_CFLAGS="-O3 -fno-slp-vectorize -fno-vectorize"
mkdir -p out/wasm
pkg=$(tools/wasm_pkg.sh)
tools/clever.sh wasm "$pkg" --require-noabort -o out/wasm/clever_json.wasm > out/wasm/llvm.log 2>&1 || { cat out/wasm/llvm.log; exit 1; }
tools/clever.sh wasm src/json.clvr --require-noabort --direct -o out/wasm/clever_json.direct.wasm > out/wasm/direct.log 2>&1 || { cat out/wasm/direct.log; exit 1; }
