#!/usr/bin/env bash
# Runs the Clever compiler: $CLEVER_BIN if set, else the build of the cleverlang checkout next
# to this repository. The package has no dependencies. `clever prove` finds the SAT solver
# beside the Lean toolchain (pinned by ./lean-toolchain).
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
export PATH="$HOME/.elan/bin:$PATH"
bin=${CLEVER_BIN:-$here/../cleverlang/.lake/build/bin/clever}
[[ -x $bin ]] || { echo "tools/clever.sh: no clever binary at $bin (set CLEVER_BIN)" >&2; exit 2; }
exec "$bin" "$@"
