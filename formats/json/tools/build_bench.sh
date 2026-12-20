#!/usr/bin/env bash
# Builds bench/c/bench.cpp into out/bench/bench: Clever's C (`clever c --require-noabort`),
# simdjson 5.2.0's amalgamation and yyjson 0.12.0, all with clang $CFLAGS (-O3 -mcpu=native).
# PKG=DIR builds another copy of the package (e.g. an earlier commit's json/, for the Round 1
# row of BENCHMARKS.md) into OUT=DIR instead of out/bench.
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=${CLEVER_TV:-strict}
CFLAGS=${CFLAGS:--O3 -mcpu=native}
pkg=${PKG:-json}; o=${OUT:-out/bench}
mkdir -p "$o"
tools/build_refs.sh
req=--require-noabort; [[ ${EXPERIMENT:-0} == 1 ]] && req=""
tools/clever.sh c "$pkg/json.clvr" $req -o "$o/clever_json.c" > "$o/noabort.log" 2>&1 || { cat "$o/noabort.log"; exit 1; }
tools/clever.sh header "$pkg/json.clvr" -o "$o/clever_json.h"
extra=""; grep -q clever_json_write "$o/clever_json.h" && extra="-DCLEVER_JSON_HAS_WRITE"
clang $CFLAGS -c "$o/clever_json.c" -o "$o/clever_json.o"
clang++ -std=c++20 $CFLAGS $extra -Ideps/simdjson/singleheader -Ideps/yyjson/src -I"$o" bench/c/bench.cpp \
  "$o/clever_json.o" out/ref/simdjson.o out/ref/yyjson.o -o "$o/bench"
