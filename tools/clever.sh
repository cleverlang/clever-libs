#!/usr/bin/env bash
set -euo pipefail
export PATH="$HOME/.elan/toolchains/leanprover--lean4---v4.34.0/bin:$HOME/.elan/bin:$PATH"
# Default to @lang-runtime's feat/async-io-complete compiler if present; override via CLEVER_BIN.
ASYNC_WT_BIN="/Users/betterclever/.gemini/antigravity-cli/worktrees/bfde7348-b834-41dd-b27b-86dec1da9e07/swarm-lang-runtime-6c541f07/.lake/build/bin/clever"
if [[ -z "${CLEVER_BIN:-}" ]]; then
  if [[ -x "$ASYNC_WT_BIN" ]]; then
    CLEVER_BIN="$ASYNC_WT_BIN"
  else
    CLEVER_BIN="$(command -v clever || echo /Users/betterclever/projects/cleverlang/.lake/build/bin/clever)"
  fi
fi
exec "$CLEVER_BIN" "$@"
