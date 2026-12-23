#!/usr/bin/env bash
# Delegates to cleverlang's tools/heavy.sh for host-wide heavy command locking (HEAVY overrides the path).
set -euo pipefail
for h in "${HEAVY:-}" "$HOME/projects/cleverlang/tools/heavy.sh" "$HOME/projects/clever/cleverlang/tools/heavy.sh"; do
  [[ -n $h && -x $h ]] && exec "$h" "$@"
done
echo "tools/heavy.sh: no cleverlang/tools/heavy.sh found (set HEAVY)" >&2
exit 2
