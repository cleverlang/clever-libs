#!/usr/bin/env bash
set -euo pipefail
export PATH="$HOME/.elan/toolchains/leanprover--lean4---v4.34.0/bin:$HOME/.elan/bin:$PATH"
# Allow overriding the compiler binary (e.g. @lang-runtime's feat/async-io-complete worktree build)
CLEVER_BIN="${CLEVER_BIN:-$(command -v clever || echo /Users/betterclever/projects/cleverlang/.lake/build/bin/clever)}"
exec "$CLEVER_BIN" "$@"
