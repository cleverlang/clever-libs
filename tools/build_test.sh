#!/usr/bin/env bash
# The differential drivers: out/test/driver (Clever's C at -O2) and out/test/driver-san (the
# same under ASan and UBSan). Builds the C from src/ first (clever c --require-noabort,
# strict translation validation).
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
mkdir -p out/c out/test
tools/clever.sh c src/api.clv --require-noabort -o out/c/clever_dns.c > /dev/null
tools/clever.sh header src/api.clv -o out/c/clever_dns.h
CC=${CC:-clang}
SAN="-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer"
$CC -std=c11 -O2 -mcpu=native -c out/c/clever_dns.c -o out/test/clever_dns.o
$CC -std=c11 -O1 $SAN -c out/c/clever_dns.c -o out/test/clever_dns-san.o
$CC -std=c11 -O2 -Iout/c tests/c/driver.c out/test/clever_dns.o -o out/test/driver
$CC -std=c11 -O1 $SAN -Iout/c tests/c/driver.c out/test/clever_dns-san.o -o out/test/driver-san
echo "build: ok"
$CC -std=c11 -O2 -Iout/c tests/c/dnssec_driver.c out/test/clever_dns.o -o out/test/dnssec
$CC -std=c11 -O1 $SAN -Iout/c tests/c/dnssec_driver.c out/test/clever_dns-san.o -o out/test/dnssec-san
echo "build: dnssec ok"
$CC -std=c11 -O2 -Iout/c tests/c/denial_driver.c out/test/clever_dns.o -o out/test/denial
$CC -std=c11 -O1 $SAN -Iout/c tests/c/denial_driver.c out/test/clever_dns-san.o -o out/test/denial-san
echo "build: denial ok"
$CC -std=c11 -O2 -Iout/c tests/c/chain_driver.c out/test/clever_dns.o -o out/test/chain
$CC -std=c11 -O1 $SAN -Iout/c tests/c/chain_driver.c out/test/clever_dns-san.o -o out/test/chain-san
echo "build: chain ok"
$CC -std=c11 -O2 -shared -fPIC out/c/clever_dns.c -o out/test/libclever_dns.dylib
echo "build: shared ok"
# the reference libraries (tests/refcmp.py): hickory-proto (bench/rust), ldns and libknot
(cd bench/rust && RUSTFLAGS="-C target-cpu=native" cargo build --offline --release -q)
REFS="$(pkg-config --cflags --libs libknot ldns)"
$CC -std=c11 -O2 -DWITH_REFS -Iout/c tests/c/driver.c tests/c/refs.c out/test/clever_dns.o bench/rust/target/release/libdnsref.a $REFS -o out/test/driver-refs
echo "build: refs ok"
