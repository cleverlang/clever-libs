#!/usr/bin/env bash
# Proves every module with laws and the API (its @noabort obligations), in one go, with
# tools/prove.sh's memory ceiling; reports to out/test/prove-*.log. Heavy: run it as
#   tools/heavy.sh tools/prove-all.sh
set -uo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
mkdir -p out/test
st=0
for f in $(grep -l '^law' src/*.clvr) src/api.clvr; do
  n=$(basename "$f" .clvr)
  tools/prove.sh "$f" "out/test/$n.proofs.json" > "out/test/prove-$n.log" 2>&1 || st=1
  echo "$f: $(grep -c '^proven' "out/test/prove-$n.log") proven, $(grep -Ec '^(FAILED|failed|unproven)' "out/test/prove-$n.log") not; $(grep -c '^noabort' "out/test/prove-$n.log") noabort lines; $(grep 'prove: ' "out/test/prove-$n.log" | tail -1)"
done
exit $st
