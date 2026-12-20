#!/usr/bin/env bash
# One heavy command at a time on this host: runs CMD (from this repository's root) under
# cleverlang's host-wide lock, through cleverlang's own tools/heavy.sh: its first-come,
# first-served ticket queue (shared by every session and every clever-* repository), elan
# on PATH, LEAN_NUM_THREADS=4, the laptop kept awake. Nothing in the cleverlang checkout
# is changed: the lock and its queue are runtime state in its .git directory.
#
#   tools/heavy.sh CMD ARG...
#   HEAVY_MAX_LOAD=N tools/heavy.sh ...   once holding the lock, also wait (up to
#                                         HEAVY_LOAD_WAIT s, default 600) until the
#                                         1-minute load average is below N
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
lang=${CLEVERLANG:-$here/../cleverlang}
[[ $# -gt 0 ]] || { echo "usage: tools/heavy.sh CMD ARG..." >&2; exit 2; }
[[ -x $lang/tools/heavy.sh ]] || { echo "tools/heavy.sh: no cleverlang checkout at $lang (set CLEVERLANG)" >&2; exit 2; }
cmd=$(printf '%q ' "$@")
wait_load='if [[ -n ${HEAVY_MAX_LOAD:-} ]]; then limit=${HEAVY_LOAD_WAIT:-600}; t=0;
  while :; do load=$(sysctl -n vm.loadavg | awk "{print \$2}");
    awk -v l="$load" -v m="$HEAVY_MAX_LOAD" "BEGIN { exit !(l < m) }" && break;
    (( t >= limit )) && { echo "heavy: load $load still >= $HEAVY_MAX_LOAD after ${t}s; running anyway" >&2; break; };
    (( t % 60 == 0 )) && echo "heavy: load $load >= $HEAVY_MAX_LOAD, waiting" >&2; sleep 5; t=$((t + 5)); done; fi'
cd "$lang"
exec tools/heavy.sh bash -c "cd $(printf '%q' "$here") && $wait_load && $cmd"
