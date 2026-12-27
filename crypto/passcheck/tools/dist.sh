#!/usr/bin/env bash
# out/dist/ (or DIR): the generated C and Wasm, a local build that git ignores, with the header
# (checked in as include/) and the dictionary (checked in in data/). From src/ and data/ by the compiler tools/clever.sh runs:
#   clever_passwd.c            `clever c --require-noabort` (one translation unit, no dependencies)
#   clever_passwd.h            `clever header` (the exports' prototypes and host obligations)
#   clever_passwd.wasm         `clever wasm --via-c` (LLVM: clang -O3 -msimd128)
#   clever_passwd.direct.wasm  `clever wasm --direct` (Clever's verified Wasm 2.0 emitter)
#   clever_passwd_lists.txt    zxcvbn's frequency lists as text (what a page downloads)
#   clever_passwd_dict.bin     the same lists as the trie the estimator reads (prebuilt)
# Strict translation validation throughout. tests/run.sh checks that include/ is current.
#   tools/dist.sh [DIR]
set -euo pipefail
cd "$(dirname "$0")/.."
d=${1:-out/dist}
mkdir -p "$d"
LLVM=${LLVM_BIN:-/opt/homebrew/opt/llvm/bin}
export CLEVER_TV=strict
tools/clever.sh c src/api.clvr --require-noabort -o "$d/clever_passwd.c" > /dev/null
tools/clever.sh header src/api.clvr -o "$d/clever_passwd.h"
PATH="$LLVM:$PATH" CLEVER_WASM_CFLAGS="-O3 -msimd128" tools/clever.sh wasm src/api.clvr --via-c --require-noabort -o "$d/clever_passwd.wasm" > /dev/null
tools/clever.sh wasm src/api.clvr --direct --require-noabort -o "$d/clever_passwd.direct.wasm" > /dev/null
gen=$(mktemp -d)
node tools/gen.mjs "$gen" > /dev/null
cp "$gen/data/clever_passwd_lists.txt" "$gen/data/clever_passwd_dict.bin" "$d/"
rm -rf "$gen"
# without DIR this is a refresh: the checked-in header and dictionary data follow the sources
[[ $# -gt 0 ]] || { mkdir -p include && cp "$d/clever_passwd.h" include/ && cp "$d/clever_passwd_lists.txt" "$d/clever_passwd_dict.bin" data/; }
echo "dist: $(wc -c < "$d/clever_passwd.c" | tr -d ' ') bytes of C, $(wc -c < "$d/clever_passwd.wasm" | tr -d ' ') and $(wc -c < "$d/clever_passwd.direct.wasm" | tr -d ' ') bytes of wasm; lists $(wc -c < "$d/clever_passwd_lists.txt" | tr -d ' '), trie $(wc -c < "$d/clever_passwd_dict.bin" | tr -d ' ') bytes"
