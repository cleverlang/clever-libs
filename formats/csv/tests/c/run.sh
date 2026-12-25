#!/usr/bin/env bash
# The C ABI: dist/clever_csv.c and the parallel index under ASan and UBSan against the oracle of
# tests/c/fuzz.c.   tests/c/run.sh [CASES] [SEEDS]
set -euo pipefail
cd "$(dirname "$0")/../.."
clever=${CLEVER_BIN:-clever}
cases=${1:-3000}; seeds=${2:-"1 2 3 4"}
o=out/c; mkdir -p "$o"
# the runtime of the compiler, for the threads of the parallel index
rt=${CLEVER_RUNTIME:-$(cd "$(dirname "$(readlink -f "$(command -v "$clever")")")/../../.." && pwd)/runtime}
[[ -f $rt/clever_rt.c ]] || { echo "set CLEVER_RUNTIME to the directory of clever_rt.c"; exit 1; }
pkg=$(tools/engine_pkg.sh out/engine-c)
"$clever" c "$pkg/src/abi_parallel.clvr" --require-noabort -o "$o/clever_csv_parallel.c" > /dev/null
"$clever" header "$pkg/src/abi_parallel.clvr" -o "$o/clever_csv_parallel.h"
# as shipped: strict C, no warnings
clang -std=c11 -O2 -Wall -Werror -c dist/clever_csv.c -o "$o/plain.o" & p=$!
F="-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -Idist -I$o -I$rt"
clang $F -c dist/clever_csv.c -o "$o/a.o" & a=$!
clang $F -w -c "$o/clever_csv_parallel.c" -o "$o/b.o" & b=$!
clang $F -w -c "$rt/clever_rt.c" -o "$o/r.o" & r=$!
clang $F -Wall -Werror -c tests/c/fuzz.c -o "$o/f.o" & f=$!
for j in $p $a $b $r $f; do wait "$j"; done
clang $F "$o"/{a,b,r,f}.o -o "$o/fuzz"
jobs=()
for s in $seeds; do "$o/fuzz" "$s" "$cases" & jobs+=($!); done
for j in "${jobs[@]}"; do wait "$j"; done
