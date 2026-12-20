#!/usr/bin/env bash
# Runs the pinned Clever compiler, deps/clever/clever (tools/pin_compiler.sh copies it from
# the feat-zstd-noabort cleverlang worktree and records its commit), or $CLEVER_BIN if set.
# Dependencies come from the package store in vendor/ (CLEVER_CACHE): `crypto` is a
# content-addressed snapshot of cleverlang's lib/crypto at 96856c7e, checked against its
# hash on every build (src/clever.toml).
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
export CLEVER_CACHE="${CLEVER_CACHE:-$here/vendor}"
export PATH="$HOME/.elan/bin:$PATH"
bin=${CLEVER_BIN:-$here/deps/clever/clever}
[[ -x $bin ]] || { echo "tools/clever.sh: no compiler at $bin (run tools/pin_compiler.sh)" >&2; exit 2; }
exec "$bin" "$@"
