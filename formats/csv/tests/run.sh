#!/usr/bin/env bash
# The gate: everything that must hold before a commit. The steps run beside each other.
#
#   tests/run.sh           half a minute
#   tests/run.sh --full    ten times the random inputs
#
# Needs clever 0.4.5 ($CLEVER_BIN, else `clever` on PATH), clang, node, python3 and cargo.
set -uo pipefail
cd "$(dirname "$0")/.."
export CLEVER_BIN=${CLEVER_BIN:-$(command -v clever)}
export PATH="$(dirname "$CLEVER_BIN"):$PATH"
x=1; [[ ${1:-} == --full ]] && x=10
OUT=out/test
rm -rf "$OUT"; mkdir -p "$OUT"
failed=0
names=(); pids=()
job() {
  local name=$1; shift
  "$@" > "$OUT/$name.log" 2>&1 &
  names+=("$name"); pids+=($!)
}
finish() {
  local i
  for i in "${!pids[@]}"; do
    if wait "${pids[$i]}"; then
      echo "ok   ${names[$i]}: $(tail -1 "$OUT/${names[$i]}.log" | cut -c1-150)"
    else
      tail -40 "$OUT/${names[$i]}.log" | cut -c1-600; echo "FAIL ${names[$i]}"; failed=1
    fi
  done
  names=(); pids=()
}

sources() { find src tests bench -name '*.clvr' -not -path '*/build*' | sort; }
static() {
  clever check src/laws.clvr && clever check src/abi.clvr && clever check src/abi_parallel.clvr || return 1
  clever fmt --check $(sources) || return 1
  if grep -nwE 'unsafe|extern' $(find src -name '*.clvr') | grep -vE '^[^:]+:[0-9]+:[[:space:]]*//'; then
    echo "unsafe or extern in src/"; return 1
  fi
  echo "formatted; no unsafe, no extern"
}
unit() { (cd tests/unit && clever build --no-lock --release -o build && ./build/unit); }
driver() { (cd tests/driver && clever build --no-lock --release -o build); }
rust() { (cd tests/diff_rust && cargo build --release); }
dist() {
  tools/dist.sh "$OUT/dist" || return 1
  for f in clever_csv.c clever_csv.h clever_csv.wasm clever_csv.simd.wasm; do
    cmp "$OUT/dist/$f" "dist/$f" || { echo "run tools/dist.sh"; return 1; }
  done
  echo "dist/ is what the sources give"
}

job static static
job laws tests/laws.sh $((2000 * x))
job noabort tests/noabort.sh
job unit unit
job driver driver
job rust rust
job dist dist
job readme tests/readme.sh
finish
job differential python3 -I tests/differential.py --cases $((10000 * x)) --rust
for s in 1 2 3 4; do job "fuzz-$s" python3 -I tests/fuzz.py --seed "$s" --rounds $((60 * x)); done
job c-abi tests/c/run.sh $((3000 * x)) "1 2 3 4"
job wasm node tests/wasm/run.mjs dist $((20000 * x))
finish
[[ $failed == 0 ]] && echo "all passed" || echo "FAILED"
exit $failed
