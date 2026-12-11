#!/usr/bin/env bash
# One heavy command at a time on this host: runs CMD under the host-wide lock of the
# cleverlang checkout next to this repository (its tools/heavy.sh, whose lock lives in
# cleverlang's .git, so builds, test suites, benchmarks and proofs of both repositories
# never overlap). Without that checkout the command just runs.
#   tools/heavy.sh CMD ARG...
# The whole gate under one lock:
#   $CLEVERLANG/tools/heavy.sh bash -c 'cd clever-markdown && IN_HEAVY=1 tests/run.sh'
set -euo pipefail
# already under the lock (e.g. the whole gate run through cleverlang's tools/heavy.sh with IN_HEAVY=1)
[[ -n ${IN_HEAVY:-} ]] && exec "$@"
here=$(cd "$(dirname "$0")/.." && pwd)
lang=${CLEVERLANG:-$here/../cleverlang}
if [[ -x $lang/tools/heavy.sh ]]; then
  cmd=$(printf '%q ' "$@")
  cd "$lang" && exec tools/heavy.sh bash -c "cd $(printf '%q' "$here") && $cmd"
fi
exec "$@"
