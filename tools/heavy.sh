#!/usr/bin/env bash
# Delegates to /Users/betterclever/projects/cleverlang/tools/heavy.sh for host-wide heavy command locking.
set -euo pipefail
exec /Users/betterclever/projects/cleverlang/tools/heavy.sh "$@"
