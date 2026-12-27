#!/usr/bin/env bash
# out/test/driver (Clever's C at -O2 with the references) and out/test/driver-san (Clever's C
# under ASan and UBSan), out/test/fuzz (ASan and UBSan), out/test/utf8 (exhaustive).
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p out/test
tools/build_refs.sh
P=$(pkg-config --cflags protobuf)
SAN="-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -g"
I="-Iout -Iout/gen -Iinclude -Itests/ref -Itests/c -Ibench/cpp"
src=${CLEVER_C:-out/dist/clever_proto.c}
[[ -n ${CLEVER_C:-} ]] || tools/dist.sh out/dist > /dev/null
clang -std=c11 -O2 -c "$src" -o out/test/cp.o
clang -std=c11 -O1 $SAN -c "$src" -o out/test/cp-san.o
clang -std=c11 -O2 $I -c tests/ref/clever.c -o out/test/glue.o
clang -std=c11 -O1 $SAN $I -c tests/ref/clever.c -o out/test/glue-san.o
L="$(cat out/ref/LIBS)"
ld() { "$@" 2> >(grep -v 'duplicate libraries' >&2); }
ld clang++ -std=c++17 -O2 $I $P tests/c/driver.cpp out/test/cp.o out/test/glue.o $L -o out/test/driver
ld clang++ -std=c++17 -O1 $SAN $I $P tests/c/driver.cpp out/test/cp-san.o out/test/glue-san.o $L -o out/test/driver-san
ld clang++ -std=c++17 -O1 $SAN $I $P tests/c/fuzz.cpp out/test/cp-san.o out/test/glue-san.o $L -o out/test/fuzz
clang -std=c11 -O2 $I tests/c/utf8.c out/test/cp.o -o out/test/utf8
echo "build: ok"
