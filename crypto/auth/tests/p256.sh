#!/usr/bin/env bash
# P-256 verification on edge vectors the public API cannot reach, under ASan/UBSan, and the
# generator table against its generator.
set -euo pipefail
cd "$(dirname "$0")/.."
O=out/p256
rm -rf "$O"; mkdir -p "$O"
python3 -I tools/p256_gtab.py --check
cp -R src "$O/src"
cp tests/p256/api.clvr "$O/src/api.clvr"
tools/clever.sh c "$O/src/api.clvr" --require-noabort -o "$O/p256.c" > /dev/null
python3 -I tests/p256/vectors.py > "$O/vectors.h"
clang -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -w -I "$O" tests/p256/test.c "$O/p256.c" -o "$O/test"
"$O/test"
