#!/usr/bin/env bash
# dist/: the drop-in files, regenerated from src/ by the pinned compiler (tools/clever.sh):
#   clever_utf8.c      `clever c --require-noabort` of src/ and of the AVX2 kernels (tools/build_c.sh; one
#                      translation unit, no dependencies)
#   clever_utf8.h      `clever header` (the exports' prototypes and host obligations)
#   clever_utf8.wasm   `clever wasm --direct` with the kernels of targets/wasm (Clever's verified Wasm emitter, SIMD128)
# Strict translation validation throughout. tests/run.sh checks they are current.
#   tools/dist.sh [DIR]
set -euo pipefail
cd "$(dirname "$0")/.."
d=${1:-dist}
mkdir -p "$d"
export CLEVER_TV=strict
tools/build_c.sh "$d/clever_utf8.c"
tools/clever.sh header src/api.clvr -o "$d/clever_utf8.h"
tools/clever.sh wasm "$(tools/target_src.sh wasm)" --direct -o "$d/clever_utf8.wasm"
echo "dist: $(wc -c < "$d/clever_utf8.c" | tr -d ' ') bytes of C, $(wc -c < "$d/clever_utf8.wasm" | tr -d ' ') bytes of wasm"
