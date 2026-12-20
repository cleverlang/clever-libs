#!/usr/bin/env bash
# The gate: everything that must hold before a commit (README.md, "Tests").
#
#   tests/run.sh            the fast tier: 30,000 generated cases without Unicode and 30,000
#                           with it, a few minutes
#   tests/run.sh --full     240,000 of each (and ASan/UBSan and both wasm routes on all)
#
#  1. obligations: `clever check`; `clever prove` of every module (every law proven by the
#     kernel, cached in out/prove-cache); the API's @noabort obligations exactly
#     tests/noabort.expect (all strict); `clever c --require-noabort` under
#     CLEVER_TV=strict; no trap site left (tools/sites.py)
#  2. the oracle (tests/oracle: Rust regex 1.13.2: regex::bytes with Unicode off and on,
#     regex::Regex) writes the verdicts of the hand-written cases (tests/cases/*.txt), of
#     generated cases, and the exact classes of every \p{..} query and case folding
#     (tests/cases/uclass.lst, from tools/gen_unicode.py)
#  3. C: every case compared field by field (tests/c/check.c) at -O2, then under
#     ASan/UBSan; every class's members over all scalar values (check -u);
#     tests/c/edges.c: the C ABI's boundary cases
#  4. PCRE (flag 128): every case again with the flag, which must change nothing for
#     Rust's syntax; tests/pcre/check.c against PCRE2 (hand-written cases, the step budget,
#     random patterns of look-arounds, back-references, atomic groups and \K; again under
#     ASan/UBSan) when pcre2-config finds PCRE2
#  5. wasm: the same cases through `clever wasm` (LLVM) and `clever wasm --direct`
#  6. dist/ is what tools/dist.sh makes of the sources now
#
# Expected verdicts never come from the code under test: they are Rust regex's.
# Differences listed in tests/known.txt (README.md, "Differences") are counted, not failed,
# as are size-limit differences (Rust's 10 MiB NFA limit against clever-regex's 32,768
# states) and the cases of a private list of findings under responsible disclosure
# (~/.clever-security-inbox/clever-regex-*/known-patterns.txt, never in the repository).
# Needs clang, cargo, node, python3. Heavy steps take the host lock (tools/heavy.sh).
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
C=tools/clever.sh
OUT=out/test
mkdir -p "$OUT"
full=0; [[ ${1:-} == --full ]] && full=1
fail() { echo "FAIL: $*"; exit 1; }
step() { echo "== $*"; }

step "obligations"
$C check src/api.clvr > /dev/null
total=0
for f in src/*.clvr; do
  tools/heavy.sh tools/prove.sh "$f" "$OUT/$(basename "$f" .clvr).proofs.json" > "$OUT/prove.log" 2>&1 \
    || { cat "$OUT/prove.log"; fail "clever prove $f"; }
  if grep -Eq '^(FAILED|failed|unproven)' "$OUT/prove.log"; then cat "$OUT/prove.log"; fail "a law of $f is not proven"; fi
  grep -E '^noabort' "$OUT/prove.log" | grep -v proven && fail "a @noabort obligation of $f failed"
  laws=$(grep -c '^proven' "$OUT/prove.log" || true)
  total=$((total + laws))
  [[ $laws != 0 ]] && echo "   $f: $laws laws proven"
  [[ $f == src/api.clvr ]] && cp "$OUT/prove.log" "$OUT/prove-api.log"
done
echo "   $total laws proven by the Clever kernel"
grep '^noabort' "$OUT/prove-api.log" | sed -E 's/ +/ /g' | diff -u tests/noabort.expect - || fail "the @noabort obligations differ from tests/noabort.expect"
$C c src/api.clvr --require-noabort -o "$OUT/regex.c" > "$OUT/noabort.log" 2>&1 || { cat "$OUT/noabort.log"; fail "--require-noabort"; }
$C header src/api.clvr -o "$OUT/clever_regex.h"
sites=$(python3 tools/sites.py src/api.clvr 2>&1 | grep -c '^src/' || true)
[[ $sites == 0 ]] || { python3 tools/sites.py src/api.clvr; fail "trap sites left"; }
echo "   every export @noabort(strict); no trap site left"

step "oracle: Rust regex verdicts"
(cd tests/oracle && cargo build --release -q)
ORACLE=tests/oracle/target/release/oracle
CASES="$OUT/cases"; rm -rf "$CASES"; mkdir -p "$CASES"
for f in tests/cases/*.txt; do $ORACLE expect "$f" > "$CASES/$(basename "$f" .txt).tsv"; done
n=10000; seeds="1 2 3"; [[ $full == 1 ]] && { n=20000; seeds="1 2 3 4 5 11 12 13 14 15 21 22"; }
for s in $seeds; do $ORACLE gen "$s" "$n" > "$CASES/gen-$s.tsv"; done
for s in $seeds; do $ORACLE ugen "$s" "$n" > "$CASES/ugen-$s.tsv"; done
$ORACLE uclass tests/cases/uclass.lst > "$OUT/uclass.tsv"
PRIV="$OUT/private-known.txt"
cat ~/.clever-security-inbox/clever-regex-*/known-patterns.txt > "$PRIV" 2>/dev/null || : > "$PRIV"
echo "   $(cat "$CASES"/*.tsv | wc -l | tr -d ' ') cases ($(cat "$CASES"/ugen-*.tsv "$CASES"/unicode.tsv | wc -l | tr -d ' ') Unicode), $(wc -l < "$OUT/uclass.tsv" | tr -d ' ') classes"

step "C: -O2, ASan/UBSan, ABI edges"
clang -O2 -w -I "$OUT" tests/c/check.c "$OUT/regex.c" -o "$OUT/check"
"$OUT/check" -k tests/known.txt -p "$PRIV" "$CASES"/*.tsv
"$OUT/check" -u "$OUT/uclass.tsv"
clang -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=all -I "$OUT" tests/c/check.c "$OUT/regex.c" -o "$OUT/check_asan"
if [[ $full == 1 ]]; then tools/heavy.sh "$OUT/check_asan" -k tests/known.txt -p "$PRIV" "$CASES"/*.tsv
else "$OUT/check_asan" -k tests/known.txt -p "$PRIV" "$CASES"/edge.tsv "$CASES"/gen-1.tsv "$CASES"/unicode.tsv "$CASES"/ugen-1.tsv; fi
clang -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=all -I "$OUT" tests/c/edges.c "$OUT/regex.c" -o "$OUT/edges_asan"
"$OUT/edges_asan"

step "PCRE: the flag alone, and PCRE2's verdicts"
"$OUT/check" -x 128 -k tests/known.txt -p "$PRIV" "$CASES"/*.tsv
if command -v pcre2-config > /dev/null; then
  clang -O2 -w -I "$OUT" $(pcre2-config --cflags) tests/pcre/check.c "$OUT/regex.c" $(pcre2-config --libs8) -o "$OUT/pcheck"
  "$OUT/pcheck" tests/pcre/cases.txt
  "$OUT/pcheck" -b
  pn=5000; pseeds="1 2 3"; [[ $full == 1 ]] && { pn=20000; pseeds="1 2 3 4 5 6 7 8"; }
  for s in $pseeds; do "$OUT/pcheck" -g "$s" "$pn"; done
  clang -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=all -I "$OUT" $(pcre2-config --cflags) tests/pcre/check.c "$OUT/regex.c" $(pcre2-config --libs8) -o "$OUT/pcheck_asan"
  "$OUT/pcheck_asan" tests/pcre/cases.txt
  "$OUT/pcheck_asan" -b
  "$OUT/pcheck_asan" -g 9 2000
else echo "   (no pcre2-config: PCRE2 comparison skipped)"; fi

step "wasm: LLVM route and clever wasm --direct"
$C wasm src/api.clvr -o "$OUT/regex.llvm.wasm"
$C wasm src/api.clvr --direct -o "$OUT/regex.direct.wasm"
command -v wasm-validate > /dev/null && wasm-validate "$OUT/regex.direct.wasm"
if [[ $full == 1 ]]; then node tests/wasm/check.mjs "tests/known.txt,$PRIV" "$OUT/regex.llvm.wasm,$OUT/regex.direct.wasm" "$CASES"/*.tsv
else node tests/wasm/check.mjs "tests/known.txt,$PRIV" "$OUT/regex.llvm.wasm,$OUT/regex.direct.wasm" "$CASES"/edge.tsv "$CASES"/gen-2.tsv "$CASES"/unicode.tsv "$CASES"/ugen-2.tsv; fi

step "dist/ is current"
tools/dist.sh "$OUT/dist" > /dev/null
for f in clever_regex.c clever_regex.h clever_regex.wasm; do
  cmp -s "$OUT/dist/$f" "dist/$f" || fail "dist/$f differs from what the sources and this compiler give: run tools/dist.sh"
done
echo "   dist/ regenerates byte for byte"
echo "== all passed"
