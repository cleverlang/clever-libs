#!/usr/bin/env bash
# The benchmark (BENCHMARKS.md): clever-x509's drop-in C (dist/, clang -O3 -mcpu=native),
# OpenSSL 4.1.0 (Homebrew openssl@4) and rustls-webpki 0.103.16 with aws-lc-rs 1.19.0
# (bench/rust, --release, -C target-cpu=native) in one binary; then both wasm modules
# (bench/wasm/bench.mjs). The whole run holds the host lock (tools/heavy.sh), once the
# 1-minute load average is below 4. Raw output: bench/results/native.txt, wasm.txt.
#   bench/run.sh [ROUNDS] [MS]
set -euo pipefail
cd "$(dirname "$0")/.."
rounds=${1:-15}; ms=${2:-150}
export CLEVER_TV=strict
tools/dist.sh out/benchrun/dist > /dev/null
for f in clever_x509.c clever_x509.h clever_x509.wasm clever_x509.llvm.wasm; do
  cmp -s "out/benchrun/dist/$f" "dist/$f" || { echo "dist/ is not current: run tools/dist.sh" >&2; exit 1; }
done
HEAVY_MAX_LOAD=4 tools/heavy.sh bench/inner.sh "$rounds" "$ms"
