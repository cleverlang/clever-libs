#!/usr/bin/env bash
# One heavy or timed command at a time: delegates to cleverlang's tools/heavy.sh, run from
# THIS repository (that script takes the lock of the git directory of its working directory,
# so nothing is ever written outside this checkout). Because that lock is per repository, this
# wrapper first waits, read-only, until cleverlang's own lock and the host lock the sibling
# repositories use (/tmp/clever-heavy.lock) have no live owner.
#   tools/heavy.sh CMD ARG...
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
lang=${CLEVERLANG:-$here/../cleverlang}
busy() {
  local l owner
  for l in "$lang/.git/clever-heavy.lock" /tmp/clever-heavy.lock; do
    [[ -d $l ]] || continue
    owner=$(cat "$l/pid" 2>/dev/null || true)
    [[ -n $owner ]] && kill -0 "$owner" 2>/dev/null && return 0
  done
  return 1
}
t=0
while busy; do
  (( t % 60 == 0 )) && echo "heavy: another repository holds its heavy lock; waiting (${t}s)" >&2
  sleep 2; t=$((t + 2))
done
cd "$here"
exec "$lang/tools/heavy.sh" "$@"
