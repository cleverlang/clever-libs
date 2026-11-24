#!/usr/bin/env bash
# The C baselines from source at -O3 -mcpu=native into out/refs/: ldns 1.9.2 (OpenSSL 3
# from Homebrew for its crypto) and c-ares 1.34.9, the tarballs in deps/src checked against
# deps/SHA256. libknot is Homebrew's knot 3.6.2 (its build needs gnutls, lmdb and
# userspace-rcu; BENCHMARKS.md says so). Run under the host lock (tools/heavy.sh).
set -euo pipefail
cd "$(dirname "$0")/.."
(cd deps/src && shasum -a 256 -c ../SHA256)
R=$PWD/out/refs
mkdir -p "$R/src"
export CFLAGS="-O3 -mcpu=native -DNDEBUG"
if [[ ! -f $R/lib/libldns.a ]]; then
  rm -rf "$R/src/ldns-1.9.2"; tar -xzf deps/src/ldns-1.9.2.tar.gz -C "$R/src"
  (cd "$R/src/ldns-1.9.2" && ./configure -q --prefix="$R" --disable-shared --with-ssl="$(brew --prefix openssl@3)" \
     --without-drill --without-examples --disable-dane-ta-usage > /dev/null && make -s -j6 > /dev/null && make -s install > /dev/null)
fi
if [[ ! -f $R/lib/libcares.a ]]; then
  rm -rf "$R/src/c-ares-1.34.9"; tar -xzf deps/src/c-ares-1.34.9.tar.gz -C "$R/src"
  (cd "$R/src/c-ares-1.34.9" && cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_FLAGS_RELEASE="$CFLAGS" \
     -DCARES_STATIC=ON -DCARES_SHARED=OFF -DCARES_BUILD_TOOLS=OFF -DCMAKE_INSTALL_PREFIX="$R" > /dev/null &&
   cmake --build build -j6 > /dev/null && cmake --install build > /dev/null)
fi
ls "$R/lib"/libldns.a "$R/lib"/libcares.a
