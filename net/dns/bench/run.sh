#!/usr/bin/env bash
# The benchmark, in two steps, each under the host lock (so neither holds it long):
#   tools/heavy.sh bench/run.sh build      out/dist/clever_dns.c at -O3 -mcpu=native, the Rust
#                                          baseline, the C baselines (bench/build_refs.sh)
#   tools/heavy.sh bench/run.sh run [N]    N paired rounds (default 15) into
#                                          out/bench/results.jsonl, then the tables
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p out/bench
if [[ ${1:-} == run ]]; then
  out/bench/bench "${2:-15}" > out/bench/results.jsonl
  python3 -I bench/report.py out/bench/results.jsonl
  exit 0
fi
bench/build_refs.sh > /dev/null
(cd bench/rust && RUSTFLAGS="-C target-cpu=native" cargo build --offline --release -q)
R=out/refs
tools/dist.sh out/dist > /dev/null
clang -std=c11 -O3 -mcpu=native -DNDEBUG -Iinclude -I$R/include -I"$(brew --prefix openssl@3)/include" -I"$(brew --prefix gnutls)/include" $(pkg-config --cflags libknot) \
  bench/bench.c out/dist/clever_dns.c bench/rust/target/release/libdnsref.a \
  $R/lib/libldns.a $R/lib/libcares.a -L"$(brew --prefix openssl@3)/lib" -lcrypto $(pkg-config --libs libknot) \
  -framework Security -framework CoreFoundation -framework SystemConfiguration -lresolv -o out/bench/bench
echo "bench: built out/bench/bench"
