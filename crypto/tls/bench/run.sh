#!/usr/bin/env bash
# The benchmark (BENCHMARKS.md): builds Clever's generated C (out/dist/, clang -O3 -mcpu=native),
# the OpenSSL 4.1.0 side (bench/c/ossl.c against Homebrew's openssl@4) and the rustls side
# (bench/rust, --release, target-cpu=native) into one binary per suite, and both wasm routes; then runs
#   bench/c/bench.c       15 rounds of ~150 ms per implementation: handshakes, records
#   bench/wasm/bench.mjs  15 rounds: `clever wasm --direct` against the LLVM route
# under the host lock (tools/heavy.sh), each once the 1-minute load average is below 4.
# Raw logs: bench/results/{aes,chacha}.txt, bench/results/wasm.txt; tables: bench/report.py.
#   bench/run.sh [ROUNDS] [MS]
set -euo pipefail
cd "$(dirname "$0")/.."
rounds=${1:-15}; ms=${2:-150}
B=out/benchrun
mkdir -p "$B" bench/results
export CLEVER_TV=strict
tools/dist.sh out/dist > /dev/null
tools/heavy.sh bench/rust/build.sh out/rust > /dev/null
HEAVY_MAX_LOAD=4 tools/heavy.sh bench/native.sh "$rounds" "$ms"
tools/clever.sh wasm src/api.clvr --require-noabort -o "$B/tls13.llvm.wasm" > /dev/null
{
  echo "# $(date -u +%Y-%m-%dT%H:%M:%SZ) node $(node --version)"
  HEAVY_MAX_LOAD=4 tools/heavy.sh node bench/wasm/bench.mjs out/dist/clever_tls13.wasm "$B/tls13.llvm.wasm" tests/certs "$rounds" "$ms"
} | tee bench/results/wasm.txt
