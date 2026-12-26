#!/usr/bin/env bash
# The gate: everything that must hold before a commit. The steps run beside each other.
#
#   tests/run.sh           half a minute
#   tests/run.sh --full    ten times the random inputs
#
# Needs clever 0.4.5 ($CLEVER_BIN, else `clever` on PATH), LLVM's opt, llc and llvm-ar, clang, node,
# python3 and cargo; the Go, Java and Swift bindings are tested where their tools are.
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
  cmp "$OUT/dist/clever_csv.h" include/clever_csv.h &&
    cmp "$OUT/dist/ffi.rs" bindings/rust/src/ffi.rs || {
      echo "the exports changed: tools/dist.sh, then copy out/dist/clever_csv.h to include/ and out/dist/ffi.rs to bindings/rust/src/"
      return 1
    }
  # the archive alone is enough, and asks for nothing but the memory functions of libc
  local other
  other=$(nm -u "$OUT/dist/libclever_csv.a" | awk 'NF && !/:$/ { print $NF }' | grep -vE '^_?(memcpy|memmove|memset|bzero)$')
  [[ -z $other ]] || { echo "undefined in libclever_csv.a: $other"; return 1; }
  printf '#include "clever_csv.h"\nint main(void) { return clever_csv_index_size(0) == 0; }\n' > "$OUT/link.c"
  clang -std=c11 -Wall -Werror -Iinclude "$OUT/link.c" "$OUT/dist/libclever_csv.a" -o "$OUT/link" &&
    "$OUT/link" || return 1
  if git ls-files . | grep -E '(^|/)dist/|\.wasm$|\.(a|o|so|dylib|ll|bc)$'; then echo "built files are in git"; return 1; fi
  echo "include/ and ffi.rs are what the sources give; libclever_csv.a links"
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
job wasm node tests/wasm/run.mjs "$OUT/dist" $((20000 * x))
job bindings tests/bindings.sh "$OUT/dist"
finish
[[ $failed == 0 ]] && echo "all passed" || echo "FAILED"
exit $failed
