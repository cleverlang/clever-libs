#!/usr/bin/env bash
# Acquire the same lock as the CleverLang worktrees, then run in the caller's directory.
set -euo pipefail
if [[ ${CLEVER_PQ_HEAVY_LOCKED:-} == 1 ]]; then
  exec "$@"
fi
heavy=${CLEVER_HEAVY:-"$HOME/projects/clever/cleverlang/tools/heavy.sh"}
caller=$PWD
cd "$(dirname "$heavy")/.."
exec "$heavy" bash -c 'cd "$1"; shift; export CLEVER_PQ_HEAVY_LOCKED=1; exec "$@"' _ "$caller" "$@"
