#!/usr/bin/env bash
# The gate: everything that must hold before a commit.
#
#   tests/run.sh            the fast tier
#   tests/run.sh --full     60,000 differential cases (3 seeds), 240,000 fuzz iterations, the
#                           planted bugs
#
#  1. generated files are current (tools/gen.sh --check); no `unsafe` in src/
#  2. laws: every law of src/laws.clvr proven by the kernel; src/tested.clvr passes `clever test`
#     and is exactly tests/tested_laws.txt; the UTF-8 tables of the laws are the vectors'
#  3. obligations: every export @noabort(strict) and proven, exactly tests/noabort.expect; no
#     trap site for C or wasm (tools/sites.py); `clever c --require-noabort`
#  4. dist/ is what the sources give (tools/dist.sh, which also requires 0 traps in the C and
#     0 imports, 0 `unreachable` in the wasm), and compiles without warnings
#  5. vectors, differential test (model, references, ASan/UBSan, wasm), fuzzing, wasm smoke
#
# Heavy steps take the host lock (tools/heavy.sh). CLEVER_TV=strict throughout.
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
C=tools/clever.sh
OUT=out/test
mkdir -p "$OUT"
full=0; [[ ${1:-} == --full ]] && full=1
fail() { echo "FAIL: $*"; exit 1; }
step() { echo "== $*"; }

step "generated files, sources"
tools/gen.sh --check || fail "a generated file is stale: run tools/gen.sh"
tools/gen.sh
if grep -nE '\bunsafe\b' src/*.clvr; then fail "unsafe in src/"; fi
python3 -I tests/tables.py || fail "UTF-8 tables"
python3 -I tests/compiler.py || fail "schema compiler"

# The steps below do not depend on each other and run side by side, each with its output in
# out/test/step-NAME.log; what they check, and that every one must pass, is as if in a row.
laws() {
  tools/heavy.sh tools/prove.sh src/laws.clvr "$OUT/laws.proofs.json" > "$OUT/laws.log" 2>&1 || { tail -20 "$OUT/laws.log"; fail "clever prove src/laws.clvr"; }
  n=$(grep -c '^proven' "$OUT/laws.log" || true)
  [[ $n == $(grep -c '^law ' src/laws.clvr) ]] || fail "$n laws proven of $(grep -c '^law ' src/laws.clvr)"
  echo "   $n laws proven"
}
tested() {
  grep -E '^law' src/tested.clvr | sed -E 's/^law ([a-z0-9_]+).*/\1/' | diff -u tests/tested_laws.txt - || fail "tests/tested_laws.txt"
  $C test src/tested.clvr --n $([[ $full == 1 ]] && echo 50000 || echo 5000) > "$OUT/tested.log" 2>&1 || { cat "$OUT/tested.log"; fail "a tested law fails"; }
  grep -q ", 0 failed, 0 untested" "$OUT/tested.log" || fail "a tested law fails"
  echo "   $(grep -c . tests/tested_laws.txt) laws tested"
}
obligations() {
  tools/heavy.sh tools/prove.sh src/api.clvr "$OUT/api.proofs.json" > "$OUT/api.log" 2>&1 || { tail -20 "$OUT/api.log"; fail "clever prove src/api.clvr"; }
  grep '^noabort' "$OUT/api.log" | sed -E 's/ +/ /g' | diff -u tests/noabort.expect - || fail "noabort obligations"
  [[ $(grep -c '^@noabort(strict)$' src/api.clvr) == $(grep -c '^export fun' src/api.clvr) ]] || fail "an export is not @noabort(strict)"
  echo "   $(grep -c . tests/noabort.expect) exports @noabort(strict), proven"
}
sites() {
  python3 -I tools/sites.py src/api.clvr --target $1 > "$OUT/sites-$1.log" 2>&1 || fail "sites.py"
  grep -q '^no trap sites$' "$OUT/sites-$1.log" || { cat "$OUT/sites-$1.log"; fail "trap sites ($1)"; }
  echo "   no trap site ($1)"
}
dist() {
  tools/heavy.sh tools/dist.sh "$OUT/dist" | sed 's/^/   /'
  for f in clever_proto.c clever_proto.h clever_proto.wasm; do cmp "$OUT/dist/$f" "dist/$f" || fail "dist/$f is stale: run tools/dist.sh"; done
  clang -std=c11 -O2 -Wall -Wextra -Wno-unused-variable -Wno-unused-but-set-variable -Wno-unused-label -Wno-unused-parameter -Werror -Idist tests/c/smoke.c dist/clever_proto.c -o "$OUT/smoke" && "$OUT/smoke" | sed 's/^/   /' || fail "smoke"
  node --no-maglev tests/wasm/run.mjs dist/clever_proto.wasm --smoke | sed 's/^/   /'
  [[ ${PIPESTATUS[0]} == 0 ]] || fail "wasm smoke"
}
utf8() { tools/heavy.sh out/test/utf8 | sed 's/^/   /'; [[ ${PIPESTATUS[0]} == 0 ]] || fail "utf8"; }
vectors() { python3 -I tests/vectors.py | sed 's/^/   /'; [[ ${PIPESTATUS[0]} == 0 ]] || fail "vectors"; }
difftest() {
  tools/heavy.sh python3 -I tests/difftest.py --n 20000 --seed $1 --san --wasm dist/clever_proto.wasm | sed 's/^/   /'
  [[ ${PIPESTATUS[0]} == 0 ]] || fail "difftest seed $1"
}
fuzz() {
  tools/heavy.sh out/test/fuzz $([[ $full == 1 ]] && echo 60000 || echo 20000) $1 out/test/cases-1.bin 2> "$OUT/fuzz-$1.err" | sed 's/^/   /'
  [[ ${PIPESTATUS[0]} == 0 ]] || { grep -a 'fuzz:\|ERROR\|runtime error' "$OUT/fuzz-$1.err" | tail -5; fail "fuzz seed $1"; }
}
all() {  # runs each argument ("NAME ARG") at once, prints their outputs in order
  local pids=() i=0 bad=0
  for x in "$@"; do ( $x ) > "$OUT/step-${x// /-}.log" 2>&1 & pids+=($!); done
  for x in "$@"; do
    wait "${pids[$i]}" || bad=1
    cat "$OUT/step-${x// /-}.log"; i=$((i + 1))
  done
  return $bad
}

step "laws, obligations, dist"
all laws tested obligations "sites c" "sites wasm" dist || exit 1

step "vectors, differential, fuzz"
tools/heavy.sh tools/build_test.sh > "$OUT/build.log" 2>&1 || { tail -20 "$OUT/build.log"; fail "build"; }
# (the fuzzer starts from seed 1's cases)
if [[ $full == 1 ]]; then
  all utf8 vectors "difftest 1" "difftest 2" "difftest 3" || exit 1
  all "fuzz 11" "fuzz 12" "fuzz 13" "fuzz 14" || exit 1
else
  all utf8 vectors "difftest 1" || exit 1
  all "fuzz 11" || exit 1
fi

if [[ $full == 1 ]]; then
  step "planted bugs"
  python3 -I tests/mutants.py > "$OUT/mutants.log" 2>&1 || { grep -v '^killed' "$OUT/mutants.log"; fail "a planted bug survives"; }
  tail -1 "$OUT/mutants.log" | sed 's/^/   /'
fi
echo "== ok"
