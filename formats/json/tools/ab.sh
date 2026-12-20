#!/usr/bin/env bash
# Quick A/B while optimizing: rebuild out/bench/bench, then OP's ratio to simdjson
# (median of ROUNDS rounds, alternating) on the four standard files.
#   tools/ab.sh OP [ROUNDS] [LIB]
set -euo pipefail
cd "$(dirname "$0")/.."
op=$1; rounds=${2:-3}; lib=${3:-simdjson}
tools/build_bench.sh > /dev/null
D=deps/simdjson-data/jsonexamples
for f in twitter canada citm_catalog gsoc-2018; do
  c=(); s=()
  for r in $(seq "$rounds"); do
    c+=($(out/bench/bench time clever "$op" $D/$f.json 200 | cut -d' ' -f1))
    s+=($(out/bench/bench time "$lib" "$op" $D/$f.json 200 | cut -d' ' -f1))
  done
  python3 -c "import statistics as S,sys; c=[float(x) for x in sys.argv[1].split()]; s=[float(x) for x in sys.argv[2].split()]; print('%-13s %s clever %8.1fus %s %8.1fus ratio %.3f' % ('$f','$op',S.median(c)/1e3,'$lib',S.median(s)/1e3,S.median(c)/S.median(s)))" "${c[*]}" "${s[*]}"
done
