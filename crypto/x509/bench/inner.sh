#!/usr/bin/env bash
# bench/run.sh's body, under the host lock: build both sides, run native then wasm.
set -euo pipefail
cd "$(dirname "$0")/.."
rounds=$1; ms=$2
O=${OSSL_PREFIX:-/opt/homebrew/opt/openssl@4}
B=out/benchrun
mkdir -p "$B" bench/results
bench/rust/build.sh out/rust > /dev/null
clang -O3 -mcpu=native -w -c out/dist/clever_x509.c -o "$B/clever_x509.o"
clang -O3 -mcpu=native -w -I include -I tests/diff -I bench/rust -I "$O/include" bench/c/bench.c tests/diff/ossl.c \
  "$B/clever_x509.o" out/rust/libwebpki_shim.a -L"$O/lib" -lcrypto -Wl,-rpath,"$O/lib" -framework Security \
  -framework CoreFoundation -o "$B/bench"
{
  echo "# $(date -u +%Y-%m-%dT%H:%M:%SZ) $(sysctl -n machdep.cpu.brand_string); load $(sysctl -n vm.loadavg); $($O/bin/openssl version | head -1); rustls-webpki 0.103.16 (aws-lc-rs 1.19.0); clever-x509 $(git rev-parse --short HEAD)"
  "$B/bench" "$rounds" "$ms" tests/certs
} | tee bench/results/native.txt
{
  echo "# $(date -u +%Y-%m-%dT%H:%M:%SZ) node $(node --version); load $(sysctl -n vm.loadavg)"
  node bench/wasm/bench.mjs out/dist/clever_x509.wasm out/dist/clever_x509.llvm.wasm tests/certs "$rounds" "$ms"
} | tee bench/results/wasm.txt
