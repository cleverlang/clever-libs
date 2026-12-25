#!/usr/bin/env bash
# Mutation testing of the laws: does some law fail when a function is changed?
#
#   tests/mutate.sh [FUNCTION..]
#
# `clever spec-mutate F --fn NAME` only counts the laws of F, and most laws are in another
# file than the function they are about. So the sources, without tests, are joined into one
# file in out/mutate/ first. The result is tested, not proven, and nothing here fails on a
# surviving mutant: docs/verification.md records what survived and why. It takes about two
# minutes. Needs clever 0.4.2 and perl.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$HOME/.clever/bin:$HOME/.elan/bin:$PATH"
OUT=out/mutate
SEED=1
N=100   # random inputs per law
CAP=300 # seconds per function
JOBS=4

FUNCTIONS=(step emits scanRecord advance checkHeader utf8ErrorOffset needsQuotes fieldSize
  emitField addSize checkWidth stops plainStop findStop findStopBlocks findQuote hasSpecial
  emitAs emitUpToQuotes)
if (($#)); then FUNCTIONS=("$@"); fi

rm -rf "$OUT"
mkdir -p "$OUT"
printf '[package]\nname = "csv"\n' > "$OUT/clever.toml"
SRCS=$(ls src/*.clvr | grep -v '_test\.clvr$')
{
  echo "package csv"
  # shellcheck disable=SC2086
  { grep -h '^import ' $SRCS || true; } | sort -u
  # shellcheck disable=SC2086
  sed -e '/^package csv$/d' -e '/^import /d' $SRCS
} > "$OUT/joined.clvr"
(cd "$OUT" && clever check joined.clvr)

# Exit status 5 means that mutants survived.
printf '%s\n' "${FUNCTIONS[@]}" | xargs -P "$JOBS" -I{} bash -c '
  cd "$1" && perl -e "alarm shift; exec @ARGV" "$4" \
    clever spec-mutate joined.clvr --fn "$2" --seed "$3" --n "$5" --all > "$2.txt" 2>&1
  rc=$?
  if [[ $rc != 0 && $rc != 5 ]]; then echo "FAIL: $2: exit $rc"; cat "$2.txt"; exit 1; fi
' _ "$OUT" {} "$SEED" "$CAP" "$N"

for f in "${FUNCTIONS[@]}"; do
  sed -n -e '/^function /p' -e '/^  mutants /p' "$OUT/$f.txt"
done
echo "seed $SEED, $N random inputs per law; every mutant and verdict is in $OUT/NAME.txt"
