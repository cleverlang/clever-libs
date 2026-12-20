#!/usr/bin/env bash
# The wasm build's package: src/ with the files of wasm/ in place of src/simd/'s namesakes
# in out/wasm/json. Prints its entry file.
set -euo pipefail
cd "$(dirname "$0")/.."
d=out/wasm/json
rm -rf "$d" && mkdir -p "$d"
cp clever.toml "$d/"
cp -R src "$d/src"
cp wasm/*.clvr "$d/src/simd/"
printf '%s\n' "$d/src/json.clvr"
