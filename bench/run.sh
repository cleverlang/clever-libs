#!/usr/bin/env bash
# The benchmark (BENCHMARKS.md): clever-wg (dist/clever_wg.c, clang -O3 -mcpu=native),
# BoringTun 0.7.1 (--release, -C target-cpu=native, fat LTO) and wireguard-go in one process,
# alternating, under the heavy-command lock. Raw log: bench/results/native.txt (an existing
# log is kept as native-<its date>.txt: every recorded run stays); BENCHMARKS.md is made
# from the log by bench/report.py.
#   bench/run.sh [ROUNDS] [MS]
set -euo pipefail
cd "$(dirname "$0")/.."
rounds=${1:-15}; ms=${2:-100}
B=out/benchrun
mkdir -p "$B" bench/results
tools/dist.sh "$B/dist" > /dev/null 2>&1
cmp -s "$B/dist/clever_wg.c" dist/clever_wg.c || { echo "dist/ is not current: run tools/dist.sh" >&2; exit 1; }
bench/rust/build.sh out/rust > "$B/rust.log" 2>&1
bench/go/build.sh out/golib > "$B/go.log" 2>&1
clang -O3 -mcpu=native -w -Idist -Ibench/rust -Iout/golib bench/c/bench.c out/rust/libwgrust.a out/golib/libwggo.a \
  -framework Security -framework CoreFoundation -lresolv -o "$B/bench"
log=bench/results/native.txt
[[ -f $log ]] && mv "$log" "bench/results/native-$(sed -n 's/^# date: //p' "$log" | tr -d ':').txt"
cat > "$B/inner.sh" <<I
set -e
echo "# date: \$(date -u +%Y-%m-%dT%H:%M:%SZ)"
echo "# machine: \$(sysctl -n machdep.cpu.brand_string), macOS \$(sw_vers -productVersion), \$(sysctl -n hw.ncpu) cores"
echo "# commit: $(git rev-parse --short HEAD)\$([[ -n '$(git status --porcelain -- src dist bench/c bench/rust bench/go)' ]] && echo ' (modified)' || true); dist/clever_wg.c sha256 $(shasum -a 256 dist/clever_wg.c | cut -c1-16)"
echo "# clever-wg: $(clang --version | head -1), -O3 -mcpu=native"
echo "# BoringTun 0.7.1 (crates.io): $(rustc --version), --release, -C target-cpu=native, lto=fat, codegen-units=1"
echo "# wireguard-go v0.0.0-20261024220952-b3bc704ef0ee: $(go version | cut -d' ' -f3-)"
echo "# rounds: $rounds of about $ms ms per row and implementation, order rotated each round"
echo "# load average at start: \$(sysctl -n vm.loadavg)"
"$B/bench" $rounds $ms
echo "# load average at end: \$(sysctl -n vm.loadavg)"
I
tools/heavy.sh bash "$B/inner.sh" > "$log.tmp"
mv "$log.tmp" "$log"
bench/make_md.sh
