#!/usr/bin/env bash
# BENCHMARKS.md's WebAssembly table: dist/'s two modules, yyjson's emscripten build
# (out/wasm/yyjson.mjs, from bench/wasm/yy.c) and JSON.parse, under node --no-maglev, on
# twitter, canada and citm_catalog. Prints "file op module ns GB/s" lines. Run it under the
# host lock (tools/heavy.sh).
#   bench/wasm/run.sh [ITERS] [ROUNDS]
# MODULES="A.wasm B.wasm ..." times other builds of the modules instead (e.g. an earlier
# round's dist/, for BENCHMARKS.md's round-to-round table).
set -uo pipefail
cd "$(dirname "$0")/../.."
iters=${1:-10}; rounds=${2:-5}
D=deps/simdjson-data/jsonexamples
gbps() { python3 -c "import os,sys; print('%.3f' % (os.path.getsize(sys.argv[1]) / float(sys.argv[2])))" "$1" "$2"; }
for f in twitter canada citm_catalog; do
  for op in validate parse roundtrip; do
    for m in ${MODULES:-dist/clever_json.simd.wasm dist/clever_json.wasm}; do
      ns=$(node --no-maglev bench/wasm/bench.mjs "$m" $D/$f.json $op "$iters" "$rounds" | awk '{print $1}')
      echo "$f $op $m $ns $(gbps $D/$f.json "$ns")"
    done
    if [[ $op != validate && -f out/wasm/yyjson.mjs ]]; then
      ns=$(node --no-maglev bench/wasm/yy.mjs out/wasm/yyjson.mjs $D/$f.json $op "$iters" "$rounds" | awk '{print $1}')
      echo "$f $op yyjson.wasm $ns $(gbps $D/$f.json "$ns")"
    fi
  done
  ns=$(node --no-maglev bench/wasm/bench.mjs dist/clever_json.wasm $D/$f.json JSON.parse "$iters" "$rounds" | awk '{print $1}')
  echo "$f parse JSON.parse $ns $(gbps $D/$f.json "$ns")"
done
