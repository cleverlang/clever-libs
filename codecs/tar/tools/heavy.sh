#!/usr/bin/env bash
# Runs "$@" under the host-wide heavy-command lock ($HEAVY_SH) when that script exists, else directly.
set -euo pipefail
lock=${HEAVY_SH:-/Users/betterclever/projects/cleverlang/tools/heavy.sh}
if [[ -x $lock ]]; then exec "$lock" "$@"; fi
exec "$@"
