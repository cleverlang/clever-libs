#!/usr/bin/env bash
# Pins the Clever compiler this repository is built and measured with: copies the build of
# the cleverlang checkout next to it into deps/clever/clever and records its commit, so a
# rebuild by another lane never changes a result under us.
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
lang=${CLEVERLANG:-$here/../cleverlang}
mkdir -p "$here/deps/clever"
cp "$lang/.lake/build/bin/clever" "$here/deps/clever/clever"
echo "$(git -C "$lang" rev-parse --short=8 HEAD) $(shasum -a 256 "$here/deps/clever/clever" | cut -c1-16)" > "$here/deps/clever/COMMIT"
cat "$here/deps/clever/COMMIT"
