#!/usr/bin/env bash
# Pins the compiler this repository is built and measured with: copies the build of a
# cleverlang checkout into deps/clever/clever (not in git) and records its identity in
# deps/clever/COMMIT, so a rebuild by another session never changes a result under us.
#   tools/pin_compiler.sh [CLEVERLANG_CHECKOUT]
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
lang=${1:-$here/../cleverlang}
mkdir -p "$here/deps/clever"
cp "$lang/.lake/build/bin/clever" "$here/deps/clever/clever"
echo "$(cat "$lang/.lake/build/bin/clever.commit" 2>/dev/null || git -C "$lang" rev-parse --short=8 HEAD) $(shasum -a 256 "$here/deps/clever/clever" | cut -c1-16)" > "$here/deps/clever/COMMIT"
cat "$here/deps/clever/COMMIT"
