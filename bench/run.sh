#!/usr/bin/env bash
# The benchmark (BENCHMARKS.md): clever-quic (dist/clever_quic.c, clang -O3 -mcpu=native), quiche
# 0.30.1 (--release, fat LTO, -C target-cpu=native) and ngtcp2 1.26.0 / nghttp3 1.19.0 (-O3
# -mcpu=native, OpenSSL 3.5) in one process, alternating, through cleverlang's tools/heavy.sh
# (tools/heavy.sh here waits for the other repositories' locks, then runs it). Raw log:
# bench/results/native.txt; an existing log is kept as native-<its date>.txt, so every recorded
# run stays. BENCHMARKS.md is made from the log by bench/report.py.
#   bench/run.sh [ROUNDS] [MS]
set -euo pipefail
cd "$(dirname "$0")/.."
rounds=${1:-15}; ms=${2:-60}
B=out/benchrun
mkdir -p "$B" bench/results
tools/dist.sh "$B/dist" > /dev/null 2>&1
cmp -s "$B/dist/clever_quic.c" dist/clever_quic.c || { echo "dist/ is not current: run tools/dist.sh" >&2; exit 1; }
tools/fetch_refs.sh all > "$B/refs.log" 2>&1
tools/heavy.sh bench/rust/build.sh out/rust > "$B/rust.log" 2>&1
tools/heavy.sh bench/c/build_ngtcp2.sh > "$B/ngtcp2.log" 2>&1
bench/build.sh "$B/bench" > "$B/build.log" 2>&1
log=bench/results/native.txt
[[ -f $log ]] && mv "$log" "bench/results/native-$(sed -n 's/^# date: //p' "$log" | tr -d ':').txt"
cat > "$B/inner.sh" <<I
set -e
echo "# date: \$(date -u +%Y-%m-%dT%H:%M:%SZ)"
echo "# machine: \$(sysctl -n machdep.cpu.brand_string), macOS \$(sw_vers -productVersion), \$(sysctl -n hw.ncpu) cores"
echo "# commit: $(git rev-parse --short HEAD)\$([[ -n '$(git status --porcelain -- src dist bench/c bench/rust)' ]] && echo ' (modified)' || true); dist/clever_quic.c sha256 $(shasum -a 256 dist/clever_quic.c | cut -c1-16)"
echo "# clever-quic: $(clang --version | head -1), -O3 -mcpu=native"
echo "# quiche 0.30.1 (crates.io, visibility patch only), boring-sys $(grep -A1 'name = "boring-sys"' bench/rust/Cargo.lock | sed -n 's/version = //p' | tr -d '"'): $(rustc --version), --release, -C target-cpu=native, lto=fat, codegen-units=1"
echo "# ngtcp2 1.26.0, nghttp3 1.19.0: $(clang --version | head -1), -O3 -mcpu=native -DNDEBUG; OpenSSL $(/opt/homebrew/opt/openssl@3/bin/openssl version | cut -d' ' -f2) (Homebrew)"
echo "# rounds: $rounds of about $ms ms per row and implementation, order rotated each round"
echo "# load average at start: \$(sysctl -n vm.loadavg)"
"$B/bench" tests/vectors/rfc9001.txt $rounds $ms
echo "# load average at end: \$(sysctl -n vm.loadavg)"
I
tools/heavy.sh bash "$B/inner.sh" > "$log.tmp"
mv "$log.tmp" "$log"
{ cat bench/preamble.md; python3 -I bench/report.py "$log"; } > BENCHMARKS.md
echo "wrote $log and BENCHMARKS.md"
