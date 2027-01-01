#!/usr/bin/env bash
# out/dist/ (or DIR): the generated C and Wasm, a local build that git ignores, and the header,
# checked in as include/. From src/api.clvr by the compiler tools/clever.sh runs:
#   clever_sasl.c      `clever c --require-noabort` (one translation unit with clever-kdf's
#                      HMAC, PBKDF2 and SHA-256 inside; no dependencies)
#   clever_sasl.h      `clever header` (the exports' prototypes and host obligations), then
#                      src/abi.h (the sizes of the fixed arrays, the codes, flags and limits),
#                      as ffi.toml's header_append says
#   clever_sasl.wasm   `clever wasm --direct` (Clever's verified Wasm 2.0 emitter)
# Strict translation validation throughout. tests/run.sh checks that include/ is current.
#   tools/dist.sh [DIR]
set -euo pipefail
cd "$(dirname "$0")/.."
d=${1:-out/dist}
mkdir -p "$d"
export CLEVER_TV=strict
tools/clever.sh c src/api.clvr --require-noabort -o "$d/clever_sasl.c" > /dev/null
tools/clever.sh header src/api.clvr -o "$d/clever_sasl.h.tmp"
# the header as tools/ffi/ship.py renders it: the compiler's text, a blank line, src/abi.h
{ printf '%s\n\n' "$(cat "$d/clever_sasl.h.tmp")"; cat src/abi.h; } > "$d/clever_sasl.h"
rm -f "$d/clever_sasl.h.tmp"
tools/clever.sh wasm src/api.clvr --direct --require-noabort -o "$d/clever_sasl.wasm"
# without DIR this is a refresh: the checked-in header follows the sources
[[ $# -gt 0 ]] || { mkdir -p include && cp "$d/clever_sasl.h" include/; }
echo "dist: $(wc -c < "$d/clever_sasl.c" | tr -d ' ') bytes of C, $(wc -c < "$d/clever_sasl.wasm" | tr -d ' ') bytes of wasm"
