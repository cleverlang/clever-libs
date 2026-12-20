#!/usr/bin/env bash
# The differential drivers: out/test/driver (Clever's C at -O2) and out/test/driver-san (the
# same under ASan and UBSan). Builds the C from src/ first (clever c --require-noabort,
# strict translation validation).
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
mkdir -p out/c out/test
tools/clever.sh c src/api.clvr --require-noabort -o out/c/clever_dns.c > /dev/null
tools/clever.sh header src/api.clvr -o out/c/clever_dns.h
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
# the reference libraries (tests/refcmp.py): hickory-proto (bench/rust), ldns and c-ares
# from source under ASan/UBSan (bench/build_refs.sh san), libknot (Homebrew, not
# instrumented); the driver itself and Clever's C under ASan/UBSan too
(cd bench/rust && RUSTFLAGS="-C target-cpu=native" cargo build --offline --release -q)
bench/build_refs.sh san > /dev/null
O=$(brew --prefix openssl@3); G=$(brew --prefix gnutls); RS=out/refs-san
$CC -std=c11 -O1 $SAN -DWITH_REFS -Iout/c -I$RS/include -I$O/include -I$G/include $(pkg-config --cflags libknot) \
  tests/c/driver.c tests/c/refs.c out/test/clever_dns-san.o bench/rust/target/release/libdnsref.a \
  $RS/lib/libldns.a $RS/lib/libcares.a -L$O/lib -lcrypto $(pkg-config --libs libknot) \
  -framework Security -framework CoreFoundation -framework SystemConfiguration -lresolv -o out/test/driver-refs
echo "build: refs ok"
