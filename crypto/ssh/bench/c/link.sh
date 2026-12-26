#!/usr/bin/env bash
# bench/c/bench.c with the three implementations into OUT (out/dist/clever_ssh.c as its own object,
# clang -O3 -mcpu=native).
#   bench/c/link.sh OUT
set -euo pipefail
cd "$(dirname "$0")/../.."
ossl=${OSSL_PREFIX:-/opt/homebrew/opt/openssl@4}; v=out/openssh/openssh-10.6p2
[[ -f out/dist/clever_ssh.c ]] || tools/dist.sh out/dist > /dev/null
clang -O3 -mcpu=native -w -c out/dist/clever_ssh.c -o out/clever_ssh.bench.o
clang -O3 -mcpu=native -w -Iinclude -Ibench/c -Ibench/rust bench/c/bench.c out/clever_ssh.bench.o out/ossh/ossh.o \
  "$v/libssh.a" "$v/openbsd-compat/libopenbsd-compat.a" out/rust/libsshrust.a \
  -L"$ossl/lib" -lcrypto -lz -lresolv -Wl,-rpath,"$ossl/lib" -framework Security -framework CoreFoundation -liconv -o "$1"
