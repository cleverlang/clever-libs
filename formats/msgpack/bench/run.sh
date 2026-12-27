#!/usr/bin/env bash
# All of BENCHMARKS.md's tables. Run tests/run.sh first (it installs the pinned peers).
set -euo pipefail
cd "$(dirname "$0")"
o=../out/bench
mkdir -p $o/dump
uptime
../tools/dist.sh out/dist > /dev/null
cargo build -q --release
./target/release/msgpack-bench
echo
./target/release/msgpack-bench --dump $o/dump
../.venv/bin/python peers.py $o/dump
echo
node peers.mjs $o/dump
echo
if [[ -x ${LLVM:-/opt/homebrew/opt/llvm/bin}/clang && -x ${LLD:-/opt/homebrew/opt/lld/bin/ld64.lld} ]]; then
    ./lto.sh
else
    echo "LTO: skipped, no llvm and lld (see lto.sh)"
fi
echo
echo "| boundary | put_uint ns (range) | next ns (range) |"
echo "|---|---|---|"
clang -std=c11 -O3 -c ../out/dist/clever_msgpack.c -o $o/msgpack.o
clang -std=c11 -O3 ffi.c $o/msgpack.o -o $o/ffi-separate
clang -std=c11 -O3 -DINLINE ffi.c -o $o/ffi-inline
$o/ffi-inline
$o/ffi-separate
clang -shared $o/msgpack.o -o $o/libmsgpack.dylib
python3 ffi.py $o/libmsgpack.dylib
node ffi.mjs
uptime
