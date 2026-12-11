#!/usr/bin/env bash
# Runs the Clever compiler: $CLEVER_BIN if set, else the pinned copy deps/clever/clever
# (deps/clever/COMMIT names its cleverlang commit; tools/pin_compiler.sh makes it), else
# `clever` on PATH, else the build of a cleverlang checkout next to this repository.
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
# `clever prove` finds the SAT solver beside the Lean toolchain (`lean --print-prefix`); the
# toolchain is pinned by ./lean-toolchain (the one cleverlang is built with)
export PATH="$HOME/.elan/bin:$PATH"
if [[ -n ${CLEVER_BIN:-} ]]; then bin=$CLEVER_BIN
elif [[ -x $here/deps/clever/clever ]]; then bin=$here/deps/clever/clever
elif command -v clever >/dev/null 2>&1; then bin=$(command -v clever)
elif [[ -x $here/../cleverlang/.lake/build/bin/clever ]]; then bin=$here/../cleverlang/.lake/build/bin/clever
else echo "tools/clever.sh: no clever binary (set CLEVER_BIN)" >&2; exit 2
fi
exec "$bin" "$@"
