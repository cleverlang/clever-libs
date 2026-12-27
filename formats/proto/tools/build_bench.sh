#!/usr/bin/env bash
# out/bench/bench: Clever's C (out/dist/clever_proto.c), prost, C++ protobuf and upb in one
# process. -O3 -mcpu=native for everything compiled here; libprotobuf and libupb are the
# installed (Homebrew) builds.
set -euo pipefail
cd "$(dirname "$0")/.."
tools/build_refs.sh > /dev/null 2>&1
mkdir -p out/bench
P=$(pkg-config --cflags protobuf)
for f in out/gen/{addressbook,orderbook,telemetry}.pb.cc; do clang++ -std=c++17 -O3 -mcpu=native -DNDEBUG -Iout/gen $P -c "$f" -o "out/bench/$(basename "$f").o"; done
for f in out/gen/{addressbook,orderbook,telemetry}.upb_minitable.c; do clang -O3 -mcpu=native -DNDEBUG -Iout/gen -I"$(brew --prefix)/include" -c "$f" -o "out/bench/$(basename "$f").o"; done
tools/dist.sh out/dist > /dev/null
clang -std=c11 -O3 -mcpu=native -c out/dist/clever_proto.c -o out/bench/clever_proto.o
clang++ -std=c++17 -O2 -mcpu=native -DNDEBUG -Iout -Iout/gen -Iinclude -Itests/c -Ibench/cpp $P -I"$(brew --prefix)/include" -c bench/cpp/bench.cpp -o out/bench/bench.o
clang++ out/bench/*.o bench/rust/target/release/libprotobench.a -L"$(brew --prefix)/lib" -lupb -lutf8_range $(pkg-config --libs protobuf) -o out/bench/bench 2> >(grep -v 'duplicate libraries' >&2)
echo "bench: built"
