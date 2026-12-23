#!/usr/bin/env bash
# The sources of a target: src/ with the files of targets/TARGET in place of theirs, as
# out/src-TARGET. Prints the path of its api.clvr.
#   tools/target_src.sh wasm|x86
set -euo pipefail
cd "$(dirname "$0")/.."
t=$1
for f in targets/"$t"/*.clvr; do
  [[ -f src/$(basename "$f") ]] || { echo "tools/target_src.sh: $f replaces nothing in src/" >&2; exit 1; }
done
d=out/src-$t
mkdir -p "$d"
rm -f "$d"/*.clvr
cp src/clever.toml src/*.clvr "$d/"
cp targets/"$t"/*.clvr "$d/"
echo "$d/api.clvr"
