#!/usr/bin/env bash
# The whole benchmark, under the host lock (one invocation per tier), raw logs archived in
# bench/results/ROUND/. Nothing is filtered or re-run: every line the harness printed is
# kept, and bench/report.py writes BENCHMARKS.md from those files alone.
#   bench/run.sh NAME          e.g. bench/run.sh round1
set -euo pipefail
cd "$(dirname "$0")/.."
name=$1
bash bench/build.sh
r=bench/results/$name
[[ ! -e $r ]] || { echo "$r exists" >&2; exit 2; }
mkdir -p "$r"
{
  echo "date $(date -u +%Y-%m-%dT%H:%M:%SZ)"
  echo "host $(sysctl -n machdep.cpu.brand_string), $(sysctl -n hw.memsize | awk '{print $1/2^30}') GiB, macOS $(sw_vers -productVersion)"
  echo "clang $(clang --version | head -1)"
  echo "rustc $(rustc --version)"
  echo "clever-db sources sha256 $(cat src/*.clvr | shasum -a 256 | cut -c1-16), generated C sha256 $(shasum -a 256 out/bench/cdb.c | cut -c1-16)"
  echo "flags clang -O3 -mcpu=native; cargo --release, -C target-cpu=native, lto=fat, codegen-units=1"
  echo "disk $(df -h . | tail -1 | awk '{print $4" free, "$5" used"}')"
} > "$r/host.txt"
work=$PWD/out/bench-work
mkdir -p "$work"
export CDB_BENCH_DIR=data            # relative: Fs takes no absolute paths
tools/heavy.sh bash -c "cd '$work' && DYLD_INSERT_LIBRARIES='$PWD/out/bench/syncspy.dylib' '$PWD/out/bench/cdbbench' audit" > "$r/audit.txt"
for t in memory:${MEMORY:-11} off:${OFF:-11} normal:${NORMAL:-9} full:${FULL:-7}; do
  tier=${t%:*}; n=${t#*:}
  # other sessions do not all take the lock: wait (at most 4 minutes) for a quieter host; the
  # load is recorded either way
  for k in $(seq 1 48); do
    awk -v l="$(sysctl -n vm.loadavg | awk '{print $2}')" 'BEGIN{exit !(l < 3)}' && break
    sleep 5
  done
  tools/heavy.sh bash -c "uptime | sed 's/^/# /'; cd '$work' && '$PWD/out/bench/cdbbench' $tier $n; uptime | sed 's/^/# /'" > "$r/$tier.txt"
  echo "$tier: $(grep -c '^raw' "$r/$tier.txt") measurements"
done
rm -rf "$work"
python3 -I bench/report.py "$r" > BENCHMARKS.md   # regenerate: python3 -I bench/report.py DIR > BENCHMARKS.md
grep -E '^\*\*Total' BENCHMARKS.md
