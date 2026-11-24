#!/usr/bin/env bash
# Runs the Clever compiler with content-addressed vendor/ package cache.
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
export CLEVER_CACHE="${CLEVER_CACHE:-$here/vendor}"
export PATH="$HOME/.elan/bin:$PATH"
if [[ -n ${CLEVER_BIN:-} ]]; then bin=$CLEVER_BIN
elif command -v clever >/dev/null 2>&1; then bin=$(command -v clever)
elif [[ -x $here/../cleverlang/.lake/build/bin/clever ]]; then bin=$here/../cleverlang/.lake/build/bin/clever
else echo "tools/clever.sh: no clever binary (set CLEVER_BIN)" >&2; exit 2
fi
exec "$bin" "$@"
