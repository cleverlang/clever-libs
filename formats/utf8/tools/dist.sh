#!/usr/bin/env bash
# out/dist/ (or DIR): the generated C and Wasm, a local build that git ignores, and the header,
# checked in as include/. From src/ by the pinned compiler (tools/clever.sh):
#   clever_utf8.c      `clever c --require-noabort` of src/ and of the AVX2 kernels (tools/build_c.sh; one
#                      translation unit, no dependencies)
#   clever_utf8.h      `clever header` (the exports' prototypes and host obligations)
#   clever_utf8.wasm   `clever wasm --direct` with the kernels of targets/wasm (Clever's verified Wasm emitter, SIMD128)
# Strict translation validation throughout. tests/run.sh checks that include/ is current.
#   tools/dist.sh [DIR]
set -euo pipefail
cd "$(dirname "$0")/.."
d=${1:-out/dist}
mkdir -p "$d"
export CLEVER_TV=strict
tools/build_c.sh "$d/clever_utf8.c"
tools/clever.sh header src/api.clvr -o "$d/clever_utf8.h"
tools/clever.sh wasm "$(tools/target_src.sh wasm)" --direct -o "$d/clever_utf8.wasm"
# without DIR this is a refresh: the checked-in header follows the sources
[[ $# -gt 0 ]] || { mkdir -p include && cp "$d/clever_utf8.h" include/; }
echo "dist: $(wc -c < "$d/clever_utf8.c" | tr -d ' ') bytes of C, $(wc -c < "$d/clever_utf8.wasm" | tr -d ' ') bytes of wasm"
