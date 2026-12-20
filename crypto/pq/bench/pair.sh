#!/usr/bin/env bash
# Compare two generated clever-pq distributions in the existing native benchmark.
set -euo pipefail
if [[ $# -lt 2 || $# -gt 3 ]]; then
  echo "usage: bench/pair.sh BASELINE_DIST CANDIDATE_DIST [ROUNDS]" >&2
  exit 2
fi
base=$(cd "$1" && pwd)
candidate=$(cd "$2" && pwd)
rounds=${3:-15}
cd "$(dirname "$0")/.."
if [[ $(uname -s) == Darwin && ${CLEVER_PQ_HEAVY_LOCKED:-} != 1 ]]; then
  exec tools/heavy.sh bench/pair.sh "$base" "$candidate" "$rounds"
fi
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# Namespace the baseline ABI and its compiler-generated secret entry points
# before building both translation units into one benchmark executable.
python3 - "$base" "$work" <<'PY'
from pathlib import Path
import re
import sys

source, work = map(Path, sys.argv[1:])
header = (source / "clever_pq.h").read_text()
exports = set(re.findall(r"^\w+ ((?:pq|slhdsa)_\w+)\(", header, re.M))
if not exports:
    sys.exit("pair: the baseline header has no clever-pq exports")
secret_entries = set(re.findall(r"\bclv_s_\w+\b", (source / "clever_pq.c").read_text()))
renames = "".join(f"#define {name} baseline_{name}\n" for name in sorted(exports | secret_entries))
(work / "baseline-renames.h").write_text(renames)
(work / "clever_pq_baseline.h").write_text(re.sub(r"\b((?:pq|slhdsa)_\w+)(?=\()", r"baseline_\1", header))
PY

if [[ $(uname -m) == arm64 || $(uname -m) == aarch64 ]]; then
  target=-mcpu=native
else
  target=-march=native
fi
cc=("${CC:-clang}" -O3 "$target" -w)
ossl=${OSSL_PREFIX:-/opt/homebrew/opt/openssl@4}
oqs=${OQS_PREFIX:-/opt/homebrew/opt/liboqs}
rust=${RUST_PQ_LIB:-bench/rust/target/release/librust_pq.a}
"${cc[@]}" -include "$work/baseline-renames.h" -c "$base/clever_pq.c" -o "$work/baseline.o"
"${cc[@]}" -DPQ_BENCH_BASELINE -I "$work" -I "$candidate" -I bench/rust \
  -I "$ossl/include" -I "$oqs/include" bench/c/bench_pq.c "$candidate/clever_pq.c" \
  "$work/baseline.o" "$rust" -L"$oqs/lib" -L"$ossl/lib" -loqs -lcrypto \
  -Wl,-rpath,"$oqs/lib" -Wl,-rpath,"$ossl/lib" -o "$work/bench_pair"

busy() {
  local pid command
  for pid in $(pgrep -f '[s]ota_bench|[t]xbench|[e]estdriver' || true); do
    command=$(ps -ww -o args= -p "$pid" || true)
    if [[ $command =~ ^([^[:space:]]*/)?(sota_bench|txbench|eestdriver)[^[:space:]]*([[:space:]]|$) ||
          $command =~ ^[^[:space:]]*python[^[:space:]]*[[:space:]]+(-[^[:space:]]+[[:space:]]+)*[^[:space:]]*(sota_bench|shootout|eest)\.py([[:space:]]|$) ]]; then
      return 0
    fi
  done
  return 1
}
while busy; do sleep 2; done

if [[ -n ${BENCH_CPU:-} ]]; then
  taskset -c "$BENCH_CPU" "$work/bench_pair" "$rounds"
else
  "$work/bench_pair" "$rounds"
fi
