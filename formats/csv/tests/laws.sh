#!/usr/bin/env bash
# The laws: proven by the Clever kernel, or listed in tests/tested_laws.txt; all of them are
# tested on random inputs too.
set -euo pipefail
cd "$(dirname "$0")/.."
clever=${CLEVER_BIN:-clever}
out=out/laws; mkdir -p "$out"
# exit 4: a law without a proof
"$clever" prove src/laws.clvr -o "$out/laws.proofs.json" > "$out/prove.log" || [[ $? == 4 ]]
if grep -qE '^FAILED' "$out/prove.log"; then grep -A2 '^FAILED' "$out/prove.log"; exit 1; fi
grep '^unproven' "$out/prove.log" | awk '{ print $2 }' | sort | diff - <(sort tests/tested_laws.txt)
"$clever" test src/laws.clvr --n "${1:-2000}" > "$out/test.log" 2>&1 || { grep -v '^ok' "$out/test.log"; exit 1; }
echo "$(grep -c '^proven' "$out/prove.log") laws proven, $(grep -c . tests/tested_laws.txt) tested"
tail -1 "$out/test.log"
