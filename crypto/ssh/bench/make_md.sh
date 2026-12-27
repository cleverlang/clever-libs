#!/usr/bin/env bash
# BENCHMARKS.md = bench/preamble.md (with the list of every recorded run) + the tables of
# bench/report.py over the headline's raw log.
set -euo pipefail
cd "$(dirname "$0")/.."
runs() {
  echo "| Log | out/dist/clever_ssh.c | other heavy jobs (of samples) | load at start, end | mlkem768x25519 (Clever, russh, OpenSSH) | vs russh (wins, ties, losses) | vs OpenSSH |"
  echo "|---|---|---|---|---|---|---|"
  for f in bench/results/native-*.txt bench/results/native.txt; do
    t=$(python3 -I bench/report.py "$f")
    tally() { echo "$t" | grep -E "^\| $1 \| [0-9]+ \|" | awk -F'|' '{print $3 "," $4 "," $5}'; }
    echo "| \`$(basename "$f")\`$([[ $f == bench/results/native.txt ]] && echo ' (headline)' || true) | $(sed -n 's/.*sha256 //p' "$f") | $(sed -n 's/.*heavy job: //p' "$f") | $(awk '/^# load average/ {printf "%s%s", s, $7; s = ", "}' "$f") | $(echo "$t" | awk -F'|' '/^\| mlkem768/ {print $3 "," $4 "," $7}') | $(tally 'russh 0.65.4') | $(tally 'OpenSSH 10.6p2') |"
  done
}
runs > out/runs.md
{ python3 -I -c 'import sys; print(open("bench/preamble.md").read().replace("@RUNS@\n", open("out/runs.md").read()), end="")'; echo; python3 -I bench/report.py bench/results/native.txt; } > BENCHMARKS.md
