#!/usr/bin/env bash
# The gate: everything that must hold before a commit.
#
#   tests/run.sh            the fast tier
#   tests/run.sh --full     210,000 parser cases (3 seeds x 70,000) under ASan/UBSan and in
#                           both Wasm builds, with the reference libraries; more DNSSEC,
#                           denial, chain and name cases
#
#  1. obligations: `clever check`; every law of src/laws.clvr proven by the kernel (none
#     unproven); the @noabort obligations exactly as tests/noabort.expect has them (every
#     export `@noabort(strict)`, proven); `clever c --require-noabort`; no trap site in src/
#     for C or Wasm (tools/sites.py), no trap call in the emitted C, no trap check reachable
#     from an export in either Wasm module (tools/wasm_traps.py); no `unsafe` in src/
#  2. wasm: both builds (tools/build_wasm.sh)
#  3. parser: tests/difftest.py against the model (C -O2, ASan/UBSan, both Wasm builds),
#     with the encoder's round trip on every accepted message
#  4. DNSSEC: the RFCs' own examples (tests/rfc_vectors.py, tests/rfc_denial_test.py),
#     signatures (tests/dnssec_test.py), denial (tests/denial_test.py), chains
#     (tests/chain_test.py), each native, ASan/UBSan and both Wasm modules; the name order
#     (tests/name_test.py)
#  5. dist/ is what tools/dist.sh makes of the sources now, and builds on its own with
#     -Wall -Werror (tests/c/smoke.c)
#
# Heavy steps take the host lock (tools/heavy.sh). CLEVER_TV=strict throughout.
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
C=tools/clever.sh
PY=deps/venv/bin/python
OUT=out/test
mkdir -p "$OUT"
full=0; [[ ${1:-} == --full ]] && full=1
fail() { echo "FAIL: $*"; exit 1; }
step() { echo "== $*"; }
[[ -x deps/clever/clever && -x $PY ]] || fail "deps/ is missing: run tools/fetch_deps.sh"

step "obligations"
$C check src/api.clvr > /dev/null
tools/heavy.sh tools/prove.sh src/laws.clvr "$OUT/laws.proofs.json" > "$OUT/laws.log" 2>&1 \
  || { tail -40 "$OUT/laws.log"; fail "clever prove src/laws.clvr"; }
grep -Eq '^(FAILED|failed|unproven)' "$OUT/laws.log" && { grep -E '^(FAILED|failed|unproven)' "$OUT/laws.log" | cut -c1-200; fail "a law is not proven"; }
laws=$(grep -c '^proven' "$OUT/laws.log" || true)
[[ $laws == $(grep -c '^law ' src/laws.clvr) ]] || fail "$laws laws proven of $(grep -c '^law ' src/laws.clvr)"
tools/heavy.sh tools/build_test.sh > "$OUT/build.log" 2>&1 || { tail -30 "$OUT/build.log"; fail "build (clever c --require-noabort, drivers)"; }
$C prove src/api.clvr -o "$OUT/api.proofs.json" --cache "$OUT/prove-cache" 2>&1 | grep '^noabort' | sed -E 's/ +/ /g' \
  | diff -u tests/noabort.expect - || fail "the @noabort obligations differ from tests/noabort.expect"
[[ $(grep -c '^@noabort(strict)$' src/api.clvr) == $(grep -c '^export fun' src/api.clvr) ]] || fail "an export is not @noabort(strict)"
for t in c wasm; do
  s=$(python3 -I tools/sites.py src/api.clvr --target $t 2>&1 | grep -c '^src/' || true)
  [[ $s == 0 ]] || { python3 -I tools/sites.py src/api.clvr --target $t | grep '^src/'; fail "trap sites in src/ ($t)"; }
done
[[ $(grep -v '^ \*' out/c/clever_dns.c | grep -c '__builtin_trap()' || true) == 0 ]] || fail "a trap call in the emitted C"
if grep -nE '\bunsafe\b' src/*.clvr | grep -vE '^[^:]+:[0-9]+:\s*//'; then fail "unsafe in src/"; fi
echo "   $laws laws proven; $(grep -c . tests/noabort.expect) exports @noabort(strict), proven; no trap site in src/ (C, Wasm), none in the emitted C"

step "wasm"
tools/heavy.sh tools/build_wasm.sh > "$OUT/wasm.log" 2>&1 || { cat "$OUT/wasm.log"; fail "wasm build"; }
sed 's/^/   /' "$OUT/wasm.log"

step "parser (model, ASan/UBSan, Wasm; encoder round trip)"
W=out/wasm/clever_dns.wasm,out/wasm/clever_dns.llvm.wasm
if [[ $full == 1 ]]; then
  for seed in 1 2 3; do
    tools/heavy.sh python3 -I tests/difftest.py --n 70000 --seed $seed --san --wasm $W --refs | sed 's/^/   /'
    [[ ${PIPESTATUS[0]} == 0 ]] || fail "difftest seed $seed"
  done
else
  tools/heavy.sh python3 -I tests/difftest.py --n 20000 --seed 1 --san --wasm $W --refs | sed 's/^/   /'
  [[ ${PIPESTATUS[0]} == 0 ]] || fail "difftest"
fi

step "DNSSEC (native, ASan/UBSan, both Wasm modules)"
k=$([[ $full == 1 ]] && echo 4 || echo 1)
tools/heavy.sh bash -c "
  $PY -I tests/rfc_vectors.py --wasm $W &&
  $PY -I tests/rfc_denial_test.py --wasm $W &&
  $PY -I tests/dnssec_test.py --n $((150 * k)) --seed 1 --san --wasm $W &&
  $PY -I tests/denial_test.py --n $((1000 * k)) --seed 1 --san --wasm $W &&
  $PY -I tests/chain_test.py --n $((20 * k)) --seed 1 --san --wasm $W &&
  python3 -I tests/name_test.py --n $((100000 * k)) --seed 1" | sed 's/^/   /'
[[ ${PIPESTATUS[0]} == 0 ]] || fail "DNSSEC tests"

step "dist/ is current"
tools/heavy.sh tools/dist.sh "$OUT/dist" > /dev/null
for f in clever_dns.c clever_dns.h clever_dns.wasm clever_dns.llvm.wasm; do
  cmp -s "$OUT/dist/$f" "dist/$f" || fail "dist/$f differs from what the sources and this compiler give: run tools/dist.sh"
done
clang -std=c11 -O2 -Wall -Werror -Idist tests/c/smoke.c dist/clever_dns.c -o "$OUT/smoke" 2> "$OUT/smoke-cc.log" \
  || { cat "$OUT/smoke-cc.log"; fail "dist/clever_dns.c does not build cleanly with tests/c/smoke.c"; }
"$OUT/smoke" | sed 's/^/   /'
[[ ${PIPESTATUS[0]} == 0 ]] || fail "dist smoke test"

echo "== ok"
