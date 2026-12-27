#!/usr/bin/env bash
# The native benchmark (BENCHMARKS.md): builds out/bench/bench (out/dist/clever_utf8.c at -O3
# -mcpu=native; simdutf 9.4.0 from deps/simdutf with the same clang and flags; the Rust
# crates with -C target-cpu=native), writes the corpora (bench/corpus.py) and runs every
# workload in ROUNDS paired rounds of MS ms each. Run it under the host lock.
#   bench/run.sh [ROUNDS] [MS] [OUT.json] [FILTER]
set -euo pipefail
cd "$(dirname "$0")/.."
rounds=${1:-15}; ms=${2:-20}; out=${3:-out/bench/results.json}; filter=${4:-.}
mkdir -p out/bench out/ref
python3 -I bench/corpus.py out/corpus > /dev/null
CXX=${CXX:-clang++}; CC=${CC:-clang}
[[ out/ref/simdutf.o -nt deps/simdutf/simdutf.cpp ]] || \
  $CXX -std=c++17 -O3 -mcpu=native -DNDEBUG -c deps/simdutf/simdutf.cpp -Ideps/simdutf -o out/ref/simdutf.o
(cd bench/rust && RUSTFLAGS="-C target-cpu=native" cargo build --offline --release -q --target-dir target-native)
tools/dist.sh out/dist > /dev/null
$CC -std=c11 -O3 -mcpu=native -c out/dist/clever_utf8.c -o out/bench/clever_utf8.o
$CXX -std=c++17 -O3 -mcpu=native -Iinclude -Ideps/simdutf bench/c/bench.cpp out/bench/clever_utf8.o out/ref/simdutf.o \
  bench/rust/target-native/release/libutf8bench.a -o out/bench/bench
files=$(ls out/corpus/*.utf8 out/corpus/*.b64raw | grep -E "$filter")
out/bench/bench "$rounds" "$ms" $files > "$out"
echo "bench: $(grep -c '"op"' "$out") workloads -> $out"
