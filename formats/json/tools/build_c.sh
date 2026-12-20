#!/usr/bin/env bash
# Builds Clever's C (out/c/clever_json.c, .h; `clever c --require-noabort`) and the test
# driver tests/c/cj.c into out/c/cj (-O2) and out/c/cj-san (ASan + UBSan).
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=${CLEVER_TV:-strict}
mkdir -p out/c
tools/clever.sh c src/json.clvr --require-noabort -o out/c/clever_json.c > out/c/noabort.log 2>&1 || { cat out/c/noabort.log; exit 1; }
tools/clever.sh header src/json.clvr -o out/c/clever_json.h
clang -std=c11 -O2 -Iout/c tests/c/cj.c out/c/clever_json.c -o out/c/cj
clang -std=c11 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -Iout/c tests/c/cj.c out/c/clever_json.c -o out/c/cj-san
