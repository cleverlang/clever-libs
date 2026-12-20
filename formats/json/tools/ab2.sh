#!/usr/bin/env bash
# A/B of two versions of the package while optimizing: builds bench against json/ (B) and
# against DIR (A, a copy of an earlier json/), then alternates OP on both, ROUNDS rounds,
# and prints each file's median time, A and B, and B / A.
#   tools/ab2.sh DIR OP [ROUNDS] [FILES]
set -euo pipefail
cd "$(dirname "$0")/.."
dir=$1; op=$2; rounds=${3:-7}; files=${4:-twitter,canada,citm_catalog,gsoc-2018,github_events,twitterescaped}
export CLEVER_TV=${CLEVER_TV:-strict}
build() { # PKGDIR OUT
  mkdir -p "$2"
  tools/clever.sh c "$1/json.clvr" -o "$2/clever_json.c" > "$2/log" 2>&1 || { cat "$2/log"; exit 1; }
  tools/clever.sh header "$1/json.clvr" -o "$2/clever_json.h"
  clang -O3 -mcpu=native -c "$2/clever_json.c" -o "$2/clever_json.o"
  clang++ -std=c++20 -O3 -mcpu=native -DCLEVER_JSON_HAS_WRITE -Ideps/simdjson/singleheader -Ideps/yyjson/src -I"$2" \
    bench/c/bench.cpp "$2/clever_json.o" out/ref/simdjson.o out/ref/yyjson.o -o "$2/bench"
}
tools/build_refs.sh > /dev/null
build "$dir" out/ab/a
build json out/ab/b
D=deps/simdjson-data/jsonexamples
for f in ${files//,/ }; do
  a=(); b=()
  for r in $(seq "$rounds"); do
    a+=($(out/ab/a/bench time clever "$op" $D/$f.json 200 | cut -d' ' -f1))
    b+=($(out/ab/b/bench time clever "$op" $D/$f.json 200 | cut -d' ' -f1))
  done
  python3 -c "import statistics as S,sys; a=[float(x) for x in sys.argv[1].split()]; b=[float(x) for x in sys.argv[2].split()]; print('%-15s %-9s A %8.1fus  B %8.1fus  B/A %.3f' % ('$f','$op',S.median(a)/1e3,S.median(b)/1e3,S.median(b)/S.median(a)))" "${a[*]}" "${b[*]}"
done
