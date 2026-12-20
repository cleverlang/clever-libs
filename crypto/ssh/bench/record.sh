#!/usr/bin/env bash
# bench/run.sh until a run is undisturbed. The criterion looks at the machine, never at a result: no
# 2-second sample saw another repository's heavy job, and the 1-minute load average was below 6 at
# the start and at the end. Every run's log stays in bench/results/.
set -euo pipefail
cd "$(dirname "$0")/.."
for _ in 1 2 3 4 5 6 7 8; do
  for _ in $(seq 120); do awk -v l="$(sysctl -n vm.loadavg | awk '{print $2}')" 'BEGIN { exit !(l < 4) }' && break; sleep 5; done
  bench/run.sh "${1:-15}" "${2:-100}"
  f=bench/results/native.txt
  grep -q "heavy job: 0 of" $f && awk '/^# load average/ { if ($7 + 0 >= 6) bad = 1 } END { exit bad }' $f && { bench/make_md.sh; exit 0; }
  echo "record: the run was disturbed; again"
done
exit 1
