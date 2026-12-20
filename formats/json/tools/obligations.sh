#!/usr/bin/env bash
# The @noabort obligations that fail, one site per line with its source line (a quick loop
# while removing trap sites; the gate runs the full `clever prove`).
#   tools/obligations.sh [FILTER]
set -uo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=${CLEVER_TV:-strict}
mkdir -p out
tools/clever.sh expand src/json.clvr > out/expand.clvr
tools/clever.sh c src/json.clvr --require-noabort -o out/oblig.c 2>&1 | grep -E 'FAILED' | grep -E "${1:-.}" \
  | sed 's/.*FAILED (sites //; s/)$//' | tr ';' '\n' | sed 's/^ *//' | sort | uniq -c | sort -rn \
  | while read -r cnt fn rest; do
      l=$(echo "$rest" | grep -oE 'at [0-9]+:[0-9]+' | head -1 | sed 's/at //; s/:.*//')
      printf '%3s %-28s %-40s | %s\n' "$cnt" "$fn" "$rest" "$(sed -n "${l}p" out/expand.clvr | sed 's/^ *//' | cut -c1-90)"
    done
