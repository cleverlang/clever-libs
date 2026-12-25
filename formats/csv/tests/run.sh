#!/usr/bin/env bash
# Everything that must hold before a commit. Needs clever and clever-pkg 0.4.2, the Lean
# toolchain of ./lean-toolchain and Python 3.
set -uo pipefail
cd "$(dirname "$0")/.."
export PATH="$HOME/.clever/bin:$HOME/.elan/bin:$PATH"
OUT=out/test
rm -rf "$OUT"
mkdir -p "$OUT"
SRCS=$(ls src/*.clvr | grep -v '_test\.clvr$')
ALL=$(ls src/*.clvr tests/machine_test.clvr tests/*/main.clvr examples/*/main.clvr bench/bench/main.clvr)
failed=0

fail() { echo "FAIL: $*"; failed=1; }
step() { echo "== $*"; }

# job NAME CMD..: runs in the background, output in $OUT/NAME.log. `finish` waits for all jobs
# started since the last one and reports those that failed.
pids=()
names=()
job() {
  local name=$1
  shift
  "$@" > "$OUT/$name.log" 2>&1 &
  pids+=($!)
  names+=("$name")
}
finish() {
  local i
  for i in "${!pids[@]}"; do
    if wait "${pids[$i]}"; then
      echo "   ok ${names[$i]}"
    else
      cat "$OUT/${names[$i]}.log"
      fail "${names[$i]}"
    fi
  done
  pids=()
  names=()
}

step "check and format"
for f in src/*.clvr; do
  clever check "$f" > "$OUT/check.log" 2>&1 || { cat "$OUT/check.log"; fail "clever check $f"; }
done
clever fmt --check $ALL || fail "clever fmt --check"

step "no unsafe, no extern"
if grep -nwE 'unsafe|extern' src/*.clvr | grep -vE '^[^:]+:[0-9]+:[[:space:]]*//'; then
  fail "unsafe or extern in src/"
fi

step "prove"
# `clever prove` exits 4 when a law is unproven; which ones may be is checked below.
prove() {
  clever prove "$1" -o "$2"
  local rc=$?
  [[ $rc == 0 || $rc == 4 ]]
}
n=0
for f in $SRCS; do
  b=$(basename "$f" .clvr)
  job "prove-$b" prove "$f" "$OUT/$b.proofs.json"
  n=$((n + 1))
  if ((n % 4 == 0)); then finish; fi
done
finish
grep -q '^FAILED' "$OUT"/prove-*.log && { grep -A2 '^FAILED' "$OUT"/prove-*.log; fail "a proof fails"; }
for law in quoted_roundtrip plain_roundtrip; do
  grep -qE "^proven +$law .*axioms: propext, Classical.choice, Quot.sound\]" "$OUT/prove-laws.log" \
    || fail "$law is not proven with the standard axioms only"
done
# A generated law of Eq may be proven by one file's run (the one that declares the type, where
# Lean proves it) and unproven in the run of a file that only uses the type, which names it
# `csv::Type`. Such a law is proven.
sed -nE 's/^proven( \(clever kernel\))? +([^ ]+).*/\2/p' "$OUT"/prove-*.log | sed 's/csv:://' |
  sort -u > "$OUT/proven.txt"
awk '/^unproven/ { print $2 }' "$OUT"/prove-*.log | sed 's/csv:://' | sort -u |
  comm -23 - "$OUT/proven.txt" > "$OUT/unproven.txt"
grep -v '^#' tests/tested_laws.txt | sort > "$OUT/tested.txt"
diff -u "$OUT/tested.txt" "$OUT/unproven.txt" \
  || fail "tests/tested_laws.txt (-) and the unproven laws (+) differ"

step "laws, tests, gate"
# A law whose guard never holds on the samples fails. The report also covers the generated
# laws of Eq and Ord (the prelude's too), whose `a == b && b == c` guard random sampling
# seldom reaches; those are not our specifications and are not counted.
vacuity() {
  clever laws "$1" --vacuity -n "$2" --seed 1 > "$3"
  local rc=$?
  [[ $rc == 0 || $rc == 4 ]] && grep -q '^ok law' "$3" || { cat "$3"; return 1; }
  ! grep '^VACUOUS' "$3" | grep -vE '^VACUOUS law (Eq|Ord)\.'
}
job vacuity-laws vacuity src/laws.clvr 100 "$OUT/vacuity-laws.txt"
job vacuity-spec vacuity src/spec.clvr 50 "$OUT/vacuity-spec.txt"
job test-internal clever test tests/machine_test.clvr
job test-laws clever test src/spec.clvr --n 100 --seed 1
job test-field-laws clever test src/laws.clvr --n 100 --seed 1
job gate clever gate src/spec.clvr --allow prove -o "$OUT/receipt.json"
finish
while read -r law; do
  grep -qF "ok law $law (" "$OUT/test-laws.log" "$OUT/test-field-laws.log" || fail "law $law was not tested"
done < "$OUT/tested.txt"

step "unit tests and examples"
program() {
  local dir=$1
  rm -rf "$dir/build"
  (cd "$dir" && clever build --no-lock --release -o build) || return 1
  local bin
  bin=$(sed -n '/\[\[bin\]\]/,$s/^name = "\(.*\)"/\1/p' "$dir/clever.toml")
  "$dir/build/$bin"
}
job unit program tests/unit
for d in examples/*/; do
  job "example-$(basename "$d")" program "${d%/}"
done
finish
tail -1 "$OUT/unit.log" | sed 's/^/   unit: /'

# One after the other: both build into tests/driver/build.
step "differential and fuzz"
harnesses() {
  python3 -I tests/differential.py --cases 30000 --seed 1 &&
    python3 -I tests/fuzz.py --seed 1 --rounds 500
}
job harnesses harnesses
finish
grep -E '^(ok:|unexplained:)' "$OUT/harnesses.log" | sed 's/^/   /'

step "package dry run"
job pack clever-pkg publish --dry-run
finish

[[ $failed == 0 ]] || { echo "== FAILED"; exit 1; }
echo "== ok"
