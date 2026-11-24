#!/usr/bin/env bash
# The benchmark (BENCHMARKS.md): clever-x509's drop-in C (dist/, clang -O3 -mcpu=native),
# OpenSSL 4.1.0 (Homebrew openssl@4) and rustls-webpki 0.103.16 with aws-lc-rs
# (bench/rust, --release, -C target-cpu=native) in one binary, under the host lock once
# the 1-minute load average is below 4; then both wasm modules (bench/wasm/bench.mjs).
# Raw output: bench/results/native.txt, bench/results/wasm.txt.
#   bench/run.sh [ROUNDS] [MS]
set -euo pipefail
cd "$(dirname "$0")/.."
rounds=${1:-15}; ms=${2:-150}
O=${OSSL_PREFIX:-/opt/homebrew/opt/openssl@4}
B=out/benchrun
mkdir -p "$B" bench/results
export CLEVER_TV=strict
tools/dist.sh "$B/dist" > /dev/null
for f in clever_x509.c clever_x509.h; do cmp -s "$B/dist/$f" "dist/$f" || { echo "dist/ is not current: run tools/dist.sh" >&2; exit 1; }; done
tools/heavy.sh bench/rust/build.sh out/rust > /dev/null
clang -O3 -mcpu=native -w -c dist/clever_x509.c -o "$B/clever_x509.o"
clang -O3 -mcpu=native -w -I dist -I tests/diff -I bench/rust -I "$O/include" bench/c/bench.c tests/diff/ossl.c \
  "$B/clever_x509.o" out/rust/libwebpki_shim.a -L"$O/lib" -lcrypto -Wl,-rpath,"$O/lib" -framework Security -framework CoreFoundation -o "$B/bench"
{
  echo "# $(date -u +%Y-%m-%dT%H:%M:%SZ) $(sysctl -n machdep.cpu.brand_string); $($O/bin/openssl version | head -1); rustls-webpki 0.103.16 (aws-lc-rs 1.19.0); clever-x509 $(git rev-parse --short HEAD)"
  HEAVY_MAX_LOAD=4 tools/heavy.sh "$B/bench" "$rounds" "$ms" tests/certs
} | tee bench/results/native.txt
{
  echo "# $(date -u +%Y-%m-%dT%H:%M:%SZ) node $(node --version)"
  HEAVY_MAX_LOAD=4 tools/heavy.sh node bench/wasm/bench.mjs dist/clever_x509.wasm dist/clever_x509.llvm.wasm tests/certs "$rounds" "$ms"
} | tee bench/results/wasm.txt
