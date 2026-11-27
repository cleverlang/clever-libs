#!/usr/bin/env bash
# Builds out/bench/cdbbench: clever-db's C (clang -O3 -mcpu=native), redb from crates.io,
# Homebrew's SQLite and LMDB.
set -euo pipefail
cd "$(dirname "$0")/.."
root=$PWD
lang=${CLEVERLANG:-$root/../cleverlang}
o=$root/out/bench
mkdir -p "$o"
CLEVER_TV=strict tools/clever.sh c src/host.clvr --caps=host -o "$o/cdb.c" > /dev/null
clang -O3 -mcpu=native -w -c "$o/cdb.c" -o "$o/cdb.o"
clang -O3 -mcpu=native -w -c "$lang/runtime/clever_io.c" -o "$o/clever_io.o"
rm -f "$o/libcdb.a" && ar rcs "$o/libcdb.a" "$o/cdb.o" "$o/clever_io.o"
(cd bench/rust && RUSTFLAGS="-C target-cpu=native -L native=$o -l static=cdb -L native=${SQLITE:-/opt/homebrew/opt/sqlite}/lib -l dylib=sqlite3 -L native=${LMDB:-/opt/homebrew/opt/lmdb}/lib -l dylib=lmdb" \
  CARGO_TARGET_DIR=target cargo build --release --quiet)
cp bench/rust/target/release/cdbbench "$o/cdbbench"
otool -L "$o/cdbbench" | grep -E 'sqlite|lmdb'
clang -O2 -w -dynamiclib bench/syncspy.c -o "$o/syncspy.dylib"
