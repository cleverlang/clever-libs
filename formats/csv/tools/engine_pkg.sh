#!/usr/bin/env bash
# The engine as a package of its own in out/engine: src/core, engine.clvr and the two files of
# exports, without the API above them. The C and Wasm modules are built from it, so that they
# hold nothing of the standard library; the gate asks it for trap sites. Prints its directory.
set -euo pipefail
cd "$(dirname "$0")/.."
d=${1:-out/engine}
rm -rf "$d"
mkdir -p "$d/src"
cp clever.toml "$d/"
cp -R src/core src/engine.clvr src/abi.clvr src/abi_parallel.clvr "$d/src/"
echo "$d"
