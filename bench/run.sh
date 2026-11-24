#!/usr/bin/env bash
# Build and run the benchmark (under the host lock): dist/clever_dns.c at -O3
# -mcpu=native, the Rust baseline, the C baselines (bench/build_refs.sh); then
# out/bench/results.jsonl and BENCHMARKS.md's tables (bench/report.py).
#   tools/heavy.sh bench/run.sh [ROUNDS]
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p out/bench
bench/build_refs.sh > /dev/null
(cd bench/rust && RUSTFLAGS="-C target-cpu=native" cargo build --offline --release -q)
R=out/refs
clang -std=c11 -O3 -mcpu=native -DNDEBUG -Idist -I$R/include $(pkg-config --cflags libknot) \
  bench/bench.c dist/clever_dns.c bench/rust/target/release/libdnsref.a \
  $R/lib/libldns.a $R/lib/libcares.a -L"$(brew --prefix openssl@3)/lib" -lcrypto $(pkg-config --libs libknot) \
  -framework Security -framework CoreFoundation -framework SystemConfiguration -lresolv -o out/bench/bench
out/bench/bench "${1:-15}" > out/bench/results.jsonl
python3 -I bench/report.py out/bench/results.jsonl
