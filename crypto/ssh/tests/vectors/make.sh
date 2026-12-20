#!/usr/bin/env bash
# tests/vectors/openssh.txt (OpenSSH 10.6p2's own code makes it) and published.txt (RFCs, FIPS, ACVP).
set -euo pipefail
cd "$(dirname "$0")/../.."
ossl=${OSSL_PREFIX:-/opt/homebrew/opt/openssl@4}; v=out/openssh/openssh-10.6p2
bench/openssh/build.sh out/ossh
clang -O2 -w -I"$v" -I"$v/openbsd-compat" -I"$ossl/include" tests/vectors/genvec.c "$v/libssh.a" "$v/openbsd-compat/libopenbsd-compat.a" \
  -L"$ossl/lib" -lcrypto -lz -lresolv -Wl,-rpath,"$ossl/lib" -o out/genvec 2> out/genvec.log || { cat out/genvec.log; exit 1; }
out/genvec > tests/vectors/openssh.txt
python3 -I tests/vectors/published.py > tests/vectors/published.txt
