#!/usr/bin/env bash
# Builds the reference parsers into out/ref (cached by source time): refs (simdjson 5.2.0's
# amalgamation and yyjson 0.12.0, from deps/, with the flags Clever's C is built with) and
# rsjson-bench (serde_json 1.0.150, sonic-rs 0.5.11, offline, target-cpu=native) and
# rsjson-exact (the same with serde_json's float_roundtrip, for the differential tests).
set -euo pipefail
cd "$(dirname "$0")/.."
CXXFLAGS=${CXXFLAGS:--O3 -mcpu=native}
mkdir -p out/ref
SJ=deps/simdjson/singleheader YY=deps/yyjson/src
[[ -f $SJ/simdjson.h && -f $YY/yyjson.h ]] || { echo "build_refs: deps/simdjson and deps/yyjson missing (tools/fetch_deps.sh)" >&2; exit 2; }
if [[ ! -x out/ref/refs || tests/ref/refs.cpp -nt out/ref/refs ]]; then
  [[ out/ref/simdjson.o -nt $SJ/simdjson.cpp ]] || clang++ -std=c++20 $CXXFLAGS -I$SJ -c $SJ/simdjson.cpp -o out/ref/simdjson.o
  [[ out/ref/yyjson.o -nt $YY/yyjson.c ]] || clang $CXXFLAGS -I$YY -c $YY/yyjson.c -o out/ref/yyjson.o
  clang++ -std=c++20 $CXXFLAGS -I$SJ -I$YY tests/ref/refs.cpp out/ref/simdjson.o out/ref/yyjson.o -o out/ref/refs
fi
if command -v cargo >/dev/null 2>&1; then
  RUSTFLAGS="-C target-cpu=native" CARGO_TARGET_DIR=out/rust cargo build --release --offline --quiet --manifest-path bench/rust/Cargo.toml
  cp out/rust/release/rsjson-bench out/ref/rsjson-bench
  RUSTFLAGS="-C target-cpu=native" CARGO_TARGET_DIR=out/rust-exact cargo build --release --offline --quiet --features exact --manifest-path bench/rust/Cargo.toml
  cp out/rust-exact/release/rsjson-bench out/ref/rsjson-exact
fi
