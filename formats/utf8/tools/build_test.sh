#!/usr/bin/env bash
# The differential drivers: out/test/driver (Clever's C at -O2) and out/test/driver-san (the
# same under ASan and UBSan, simdutf included), each linked with simdutf 9.4.0 (built from
# deps/simdutf with this clang) and the Rust baselines (bench/rust, offline). Builds the C
# from src/ first (clever c --require-noabort, strict translation validation).
# Run under the host lock (tools/heavy.sh).
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
mkdir -p out/c out/test out/ref
tools/build_c.sh out/c/clever_utf8.c
# the AVX2 kernels, built for this host too: their vectors are portable C there
tools/clever.sh c "$(tools/target_src.sh x86)" --require-noabort -o out/c/x86.c > /dev/null
tools/clever.sh header src/api.clvr -o out/c/clever_utf8.h
CXX=${CXX:-clang++}; CC=${CC:-clang}
SAN="-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer"
[[ out/ref/simdutf.o -nt deps/simdutf/simdutf.cpp ]] || \
  $CXX -std=c++17 -O3 -mcpu=native -DNDEBUG -c deps/simdutf/simdutf.cpp -Ideps/simdutf -o out/ref/simdutf.o
[[ out/ref/simdutf-san.o -nt deps/simdutf/simdutf.cpp ]] || \
  $CXX -std=c++17 -O1 $SAN -c deps/simdutf/simdutf.cpp -Ideps/simdutf -o out/ref/simdutf-san.o
(cd bench/rust && cargo build --offline --release -q)
RS=bench/rust/target/release/libutf8bench.a
$CC -std=c11 -O2 -mcpu=native -c out/c/clever_utf8.c -o out/test/clever_utf8.o
$CC -std=c11 -O1 $SAN -c out/c/clever_utf8.c -o out/test/clever_utf8-san.o &
$CC -std=c11 -O1 $SAN -c out/c/x86.c -o out/test/x86-san.o
wait $!
$CXX -std=c++17 -O2 -Iout/c -Ideps/simdutf tests/c/driver.cpp out/test/clever_utf8.o out/ref/simdutf.o $RS -o out/test/driver
$CXX -std=c++17 -O1 $SAN -Iout/c -Ideps/simdutf tests/c/driver.cpp out/test/clever_utf8-san.o out/ref/simdutf-san.o $RS -o out/test/driver-san
$CXX -std=c++17 -O1 $SAN -Iout/c -Ideps/simdutf tests/c/driver.cpp out/test/x86-san.o out/ref/simdutf-san.o $RS -o out/test/driver-x86
echo "build: ok"
$CXX -std=c++17 -O2 -Iout/c -Ideps/simdutf tests/c/exhaustive.cpp out/test/clever_utf8.o out/ref/simdutf.o $RS -o out/test/exhaustive
echo "build: exhaustive ok"
