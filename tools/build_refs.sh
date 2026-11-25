#!/usr/bin/env bash
# The reference implementations, out/ref/librefs.a: protoc's C++ and upb code for proto/*.proto
# and the drivers over them (tests/ref), at -O2 -mcpu=native, against the installed protobuf
# (Homebrew); and prost (bench/rust, offline, fat LTO, target-cpu=native).
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p out/gen out/ref
P=$(pkg-config --cflags protobuf)
CXX=${CXX:-clang++}; CC=${CC:-clang}
protoc -Iproto --cpp_out=out/gen --upb_out=out/gen --upb_minitable_out=out/gen proto/*.proto
(cd bench/rust && cargo build --offline --release -q)
objs=()
for f in out/gen/*.pb.cc tests/ref/refs.cpp; do
  o=out/ref/$(basename "$f").o; objs+=("$o")
  [[ $o -nt $f && $o -nt tests/ref/refs.h ]] || $CXX -std=c++17 -O2 -mcpu=native -DNDEBUG -Iout/gen -Itests/ref $P -c "$f" -o "$o"
done
for f in out/gen/*.upb_minitable.c tests/ref/refs_upb.c; do
  o=out/ref/$(basename "$f").o; objs+=("$o")
  [[ $o -nt $f && $o -nt tests/ref/refs.h ]] || $CC -O2 -mcpu=native -DNDEBUG -Iout/gen -Itests/ref -I"$(brew --prefix)/include" -c "$f" -o "$o"
done
rm -f out/ref/librefs.a
ar rcs out/ref/librefs.a "${objs[@]}"
echo "-Lout/ref -lrefs bench/rust/target/release/libprotobench.a -L$(brew --prefix)/lib -lupb -lutf8_range $(pkg-config --libs protobuf)" > out/ref/LIBS
echo "refs: ok (protobuf $(protoc --version | cut -d' ' -f2), prost $(sed -n 's/^prost = "=\(.*\)"/\1/p' bench/rust/Cargo.toml))"
