#!/usr/bin/env bash
# The gate: everything that must hold before a commit.
#
#   tests/run.sh            the fast tier (a few minutes)
#   tests/run.sh --full     more: 210,000 differential cases under ASan/UBSan and in both
#                           Wasm builds (3 seeds x 70,000), the full exhaustive run (every
#                           3-byte Base64 tail in every option, 4-byte UTF-8 sequences),
#                           the tested laws with --n 20000
#
#  1. obligations: `clever check`; the vector tables agree three ways (tools/gen_tables.py);
#     every law of src/laws.clvr proven by the kernel (`clever prove`, none unproven); the
#     tested laws of src/tested.clvr pass `clever test` and are exactly tests/tested_laws.txt;
#     the @noabort obligations exactly as tests/noabort.expect has them (every export
#     `@noabort(strict)`, proven); `clever c --require-noabort`; no trap site in C or Wasm
#     (tools/sites.py) and no trap call in the emitted C; no `unsafe` in src/
#  2. differential: tests/difftest.py, Clever's C at -O2 (with simdutf, simdutf8, base64 and
#     base64-simd) and under ASan/UBSan, and both Wasm builds under node --no-maglev, each
#     against the model (tests/model.py)
#  3. exhaustive: tests/c/exhaustive.cpp against simdutf and the base64 crate
#  4. wasm: both builds pass wasm-validate and keep SIMD128 (tools/build_wasm.sh)
#  5. include/ is what tools/dist.sh makes of the sources now, and builds and runs on its own
#     with -Wall -Werror (tests/c/smoke.c)
#
# Needs clang, node, python3, cargo (offline), wabt and deps/ (tools/fetch_deps.sh). Heavy
# steps take the host lock (tools/heavy.sh). CLEVER_TV=strict: a function the translation
# validator rejects is an error.
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
C=tools/clever.sh
OUT=out/test
mkdir -p "$OUT"
full=0; [[ ${1:-} == --full ]] && full=1
fail() { echo "FAIL: $*"; exit 1; }
step() { echo "== $*"; }
[[ -x deps/clever/clever && -f deps/simdutf/simdutf.cpp ]] || fail "deps/ is missing: run tools/fetch_deps.sh"

step "obligations"
$C check src/api.clvr > /dev/null
python3 -I tools/gen_tables.py --check > "$OUT/tables.log" || { cat "$OUT/tables.log"; fail "the vector tables differ"; }
tools/heavy.sh tools/prove.sh src/laws.clvr "$OUT/laws.proofs.json" > "$OUT/laws.log" 2>&1 \
  || { cat "$OUT/laws.log"; fail "clever prove src/laws.clvr"; }
grep -Eq '^(FAILED|failed|unproven)' "$OUT/laws.log" && { grep -E '^(FAILED|failed|unproven)' "$OUT/laws.log"; fail "a law is not proven"; }
laws=$(grep -c '^proven' "$OUT/laws.log" || true)
[[ $laws == $(grep -c '^law ' src/laws.clvr) ]] || fail "$laws laws proven of $(grep -c '^law ' src/laws.clvr)"
grep -E '^law' src/tested.clvr | sed -E 's/^law ([a-z0-9_]+).*/\1/' | diff -u tests/tested_laws.txt - || fail "tests/tested_laws.txt is not the laws of src/tested.clvr"
tn=$([[ $full == 1 ]] && echo 20000 || echo 2000)
tools/heavy.sh $C test src/tested.clvr --n $tn > "$OUT/tested.log" 2>&1 || { cat "$OUT/tested.log"; fail "a tested law fails"; }
grep -q ", 0 failed, 0 untested" "$OUT/tested.log" || { cat "$OUT/tested.log"; fail "a tested law fails"; }
for t in x86 wasm; do # the same laws over the kernels of the other targets
  tools/heavy.sh $C test "$(dirname "$(tools/target_src.sh $t)")/tested.clvr" --n $((tn / 4)) > "$OUT/tested-$t.log" 2>&1 || { cat "$OUT/tested-$t.log"; fail "a tested law fails ($t)"; }
done
tools/heavy.sh tools/prove.sh src/api.clvr "$OUT/api.proofs.json" > "$OUT/prove.log" 2>&1 \
  || { cat "$OUT/prove.log"; fail "clever prove src/api.clvr"; }
grep '^noabort' "$OUT/prove.log" | sed -E 's/ +/ /g' | diff -u tests/noabort.expect - \
  || fail "the @noabort obligations differ from tests/noabort.expect"
[[ $(grep -c '^@noabort(strict)$' src/api.clvr) == $(grep -c '^export fun' src/api.clvr) ]] || fail "an export is not @noabort(strict)"
for t in c wasm; do
  api=src/api.clvr; [[ $t == c ]] || api=$(tools/target_src.sh wasm)
  s=$(tools/heavy.sh python3 -I tools/sites.py $api --target $t 2>&1 | grep -c '^src/' || true)
  [[ $s == 0 ]] || { python3 -I tools/sites.py $api --target $t; fail "trap sites left ($t)"; }
done
tools/heavy.sh tools/build_test.sh > "$OUT/build.log" 2>&1 || { cat "$OUT/build.log"; fail "build (clever c --require-noabort, drivers)"; }
[[ $(grep -v '^ \*' out/c/clever_utf8.c | grep -c '__builtin_trap()' || true) == 0 ]] || fail "a trap call in the emitted C"
if grep -nE '\bunsafe\b' src/*.clvr targets/*/*.clvr | grep -vE '^[^:]+:[0-9]+:\s*//'; then fail "unsafe in src/ or targets/"; fi
echo "   $laws laws proven, $(grep -c . tests/tested_laws.txt) tested (--n $tn); $(grep -c . tests/noabort.expect) exports @noabort(strict), proven; no trap site (C, Wasm)"

step "wasm"
tools/heavy.sh tools/build_wasm.sh > "$OUT/wasm.log" 2>&1 || { cat "$OUT/wasm.log"; fail "wasm build"; }
sed 's/^/   /' "$OUT/wasm.log"

step "differential"
W=out/wasm/clever_utf8.wasm,out/wasm/clever_utf8.llvm.wasm
if [[ $full == 1 ]]; then
  for seed in 1 2 3; do
    tools/heavy.sh python3 -I tests/difftest.py --n 70000 --seed $seed --san --wasm $W | sed 's/^/   /'
    [[ ${PIPESTATUS[0]} == 0 ]] || fail "difftest seed $seed"
  done
else
  tools/heavy.sh python3 -I tests/difftest.py --n 20000 --seed 1 --san --wasm $W | sed 's/^/   /'
  [[ ${PIPESTATUS[0]} == 0 ]] || fail "difftest"
fi

step "exhaustive"
tools/heavy.sh out/test/exhaustive $([[ $full == 1 ]] && echo --full) | sed 's/^/   /'
[[ ${PIPESTATUS[0]} == 0 ]] || fail "exhaustive"

step "include/ is current"
tools/heavy.sh tools/dist.sh "$OUT/dist" > /dev/null
cmp -s "$OUT/dist/clever_utf8.h" include/clever_utf8.h || fail "include/clever_utf8.h differs from what the sources and this compiler give: run tools/dist.sh"
clang -std=c11 -O2 -Wall -Werror -Iinclude tests/c/smoke.c "$OUT/dist/clever_utf8.c" -o "$OUT/smoke" 2> "$OUT/smoke-cc.log" \
  || { cat "$OUT/smoke-cc.log"; fail "$OUT/dist/clever_utf8.c does not build cleanly with tests/c/smoke.c"; }
"$OUT/smoke" | sed 's/^/   /'
[[ ${PIPESTATUS[0]} == 0 ]] || fail "dist smoke test"
# the other arms of the C: portable (-DCLEVER_NO_HW) and x86-64 SSSE3 (Rosetta 2), smoke only
clang -std=c11 -O2 -DCLEVER_NO_HW -Wall -Werror -Iinclude tests/c/smoke.c "$OUT/dist/clever_utf8.c" -o "$OUT/smoke-nohw" && "$OUT/smoke-nohw" > /dev/null \
  || fail "dist smoke test (-DCLEVER_NO_HW)"
if arch -x86_64 /usr/bin/true 2> /dev/null; then
  clang -arch x86_64 -mssse3 -std=c11 -O2 -Wall -Werror -Iinclude tests/c/smoke.c "$OUT/dist/clever_utf8.c" -o "$OUT/smoke-x86" && "$OUT/smoke-x86" > /dev/null \
    || fail "dist smoke test (x86-64)"
  clang -arch x86_64 -mavx2 -std=c11 -O2 -Wall -Werror -Iinclude tests/c/smoke.c "$OUT/dist/clever_utf8.c" -o "$OUT/smoke-avx2" && "$OUT/smoke-avx2" > /dev/null \
    || fail "dist smoke test (x86-64, AVX2)"
fi

echo "== ok"
