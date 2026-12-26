#!/usr/bin/env bash
# The C ABI against the oracle of tests/c/fuzz.c, twice:
#   release      libclever_csv.a as tools/native.sh ships it, by direct LLVM
#   sanitized    the C of the same engine under ASan and UBSan; made here, in out/c, never committed
# The parallel index needs the threads of the compiler's runtime, so it goes through C in both.
#   tests/c/run.sh [CASES] [SEEDS]
set -euo pipefail
cd "$(dirname "$0")/../.."
clever=${CLEVER_BIN:-clever}
cases=${1:-3000}; seeds=${2:-"1 2 3 4"}
o=out/c; rm -rf "$o"; mkdir -p "$o"
rt=${CLEVER_RUNTIME:-$(cd "$(dirname "$(readlink -f "$(command -v "$clever")")")/../../.." && pwd)/runtime}
[[ -f $rt/clever_rt.c ]] || { echo "set CLEVER_RUNTIME to the directory of clever_rt.c"; exit 1; }
pkg=$(tools/engine_pkg.sh out/engine-c)
"$clever" c "$pkg/src/abi.clvr" --require-noabort -o "$o/clever_csv.c" > /dev/null
"$clever" c "$pkg/src/abi_parallel.clvr" --require-noabort -o "$o/clever_csv_parallel.c" > /dev/null
"$clever" header "$pkg/src/abi_parallel.clvr" -o "$o/clever_csv_parallel.h"
I="-Iinclude -I$o -I$rt"
R="-O2 $I"
S="-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all $I"
pids=()
tools/native.sh "$o/native" & pids+=($!)
clang $R -w -c "$o/clever_csv_parallel.c" -o "$o/release-parallel.o" & pids+=($!)
clang $R -w -c "$rt/clever_rt.c" -o "$o/release-rt.o" & pids+=($!)
clang $R -Wall -Werror -c tests/c/fuzz.c -o "$o/release-fuzz.o" & pids+=($!)
clang $S -c "$o/clever_csv.c" -o "$o/san-csv.o" & pids+=($!)
clang $S -w -c "$o/clever_csv_parallel.c" -o "$o/san-parallel.o" & pids+=($!)
clang $S -w -c "$rt/clever_rt.c" -o "$o/san-rt.o" & pids+=($!)
clang $S -Wall -Werror -c tests/c/fuzz.c -o "$o/san-fuzz.o" & pids+=($!)
for j in "${pids[@]}"; do wait "$j"; done
clang "$o"/release-{fuzz,parallel,rt}.o "$o/native/libclever_csv.a" -lpthread -o "$o/fuzz-release"
clang $S "$o"/san-{fuzz,csv,parallel,rt}.o -lpthread -o "$o/fuzz-san"
pids=()
for b in release san; do
  for s in $seeds; do
    (set -o pipefail; "$o/fuzz-$b" "$s" "$cases" 2>&1 | sed "s/^/$b: /") & pids+=($!)
  done
done
for j in "${pids[@]}"; do wait "$j"; done
