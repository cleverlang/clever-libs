#!/usr/bin/env bash
# One benchmark session: builds (tools/dist.sh makes out/dist/clever_proto.c), then out/bench/bench
# under the host lock, its raw output to bench/results/DATE-NAME.csv with the environment in
# comment lines, then BENCHMARKS.md from every log there (bench/write_md.py).
#   bench/run.sh NAME [--rounds N] [--ms M]
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p out/bench
name=$1; shift
out=bench/results/$(date +%F)-$name.csv
tools/heavy.sh tools/build_bench.sh > out/bench/build.log 2>&1 || { cat out/bench/build.log; exit 1; }
cat > out/bench/session.sh <<'S'
out=$1; shift
{
  echo "# date: $(date '+%F %T')"
  echo "# host: $(sysctl -n machdep.cpu.brand_string), macOS $(sw_vers -productVersion)"
  echo "# load before: $(sysctl -n vm.loadavg)"
  echo "# clang: $(clang --version | head -1)"
  echo "# rustc: $(rustc --version); prost $(sed -n 's/^prost = "=\(.*\)"/\1/p' bench/rust/Cargo.toml), opt-level 3, lto=fat, codegen-units 1, target-cpu=native, system allocator"
  echo "# protobuf (C++ and upb): $(protoc --version | cut -d' ' -f2), Homebrew build"
  echo "# clever: compiler $(cat deps/clever/COMMIT); out/dist/clever_proto.c sha256 $(shasum -a 256 out/dist/clever_proto.c | cut -c1-16), clang -O3 -mcpu=native"
  echo "# command: out/bench/bench $*"
  out/bench/bench "$@" 2> out/bench/checks.log
  sed 's/^/# /' out/bench/checks.log
  echo "# load after: $(sysctl -n vm.loadavg)"
} > "$out"
S
tools/heavy.sh bash out/bench/session.sh "$out" "$@"
python3 -I bench/write_md.py
echo "$out"
