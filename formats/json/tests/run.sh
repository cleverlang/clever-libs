#!/usr/bin/env bash
# The gate: everything that must hold before a commit.
#
#   tests/run.sh            the fast tier (a few minutes)
#   tests/run.sh --full     the 200k-input differential run under ASan/UBSan, more seeds
#
#  1. obligations: `clever check`; `clever prove` (laws proven, cached in out/prove-cache;
#     a law that is not proven must be listed in tests/tested_laws.txt and pass its property
#     test); the @noabort obligations exactly as tests/noabort.expect has them (every export
#     `@noabort(strict)`); `clever c --require-noabort`; no trap site (tools/sites.py) and no
#     trap call in the emitted C
#  2. JSONTestSuite (tests/suite, vendored): every y_ accepted, every n_ rejected, the i_
#     ones as docs/DESIGN.md decides (tests/suite_i_accept.txt lists the accepted ones), by
#     validate and by parse
#  3. differential: tests/difftest.py, Clever's C at -O2 and under ASan/UBSan against the
#     independent model on generated and corpus inputs (parse, validate, minify), and the
#     four reference libraries against the model, every difference a documented class
#  4. wasm: `clever wasm` (LLVM, of the wasm package: tools/wasm_pkg.sh) and
#     `clever wasm --direct` (of json/), the same inputs under node --no-maglev, equal to
#     the model; the wasm package has the obligations of step 1 too
#  5. dist/ is what tools/dist.sh makes of the sources now; src/write/tables_write.clvr is what
#     tools/gen_tables.py makes
#
# Needs clang, node, python3, cargo (offline) and deps/ (tools/fetch_deps.sh). Heavy steps
# take the host lock (tools/heavy.sh). CLEVER_TV=strict: a function the translation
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
[[ -d deps/simdjson && -d deps/yyjson && -d deps/simdjson-data ]] || fail "deps/ is missing: run tools/fetch_deps.sh"

step "obligations"
$C check src/json.clvr > /dev/null
python3 -I tools/gen_tables.py --check || fail "src/write/tables_write.clvr is stale"
tools/heavy.sh tools/prove.sh src/json.clvr "$OUT/json.proofs.json" > "$OUT/prove.log" 2>&1 \
  || { cat "$OUT/prove.log"; fail "clever prove"; }
tools/heavy.sh tools/prove.sh src/laws.clvr "$OUT/laws.proofs.json" > "$OUT/laws.log" 2>&1 \
  || { cat "$OUT/laws.log"; fail "clever prove src/laws.clvr"; }
cat "$OUT/laws.log" >> "$OUT/prove.log"
if grep -Eq '^(FAILED|failed)' "$OUT/prove.log"; then cat "$OUT/prove.log"; fail "a proof fails"; fi
for law in $(grep -E '^unproven' "$OUT/prove.log" | awk '{print $2}'); do
  grep -qx "$law" tests/tested_laws.txt || fail "law $law is not proven and not in tests/tested_laws.txt"
  $C test src/laws.clvr --law "$law" --n 20000 > "$OUT/test.log" 2>&1 || { cat "$OUT/test.log"; fail "law $law fails its test"; }
done
laws=$(grep -c '^proven' "$OUT/prove.log" || true)
tested=$(grep -c '^unproven' "$OUT/prove.log" || true)
grep '^noabort' "$OUT/prove.log" | sed -E 's/ +/ /g' | diff -u tests/noabort.expect - \
  || fail "the @noabort obligations differ from tests/noabort.expect"
tools/heavy.sh tools/build_c.sh > "$OUT/build.log" 2>&1 || { cat "$OUT/build.log"; fail "build (clever c --require-noabort)"; }
sites=$(tools/heavy.sh python3 tools/sites.py src/json.clvr 2>&1 | grep -c '\.clvr:' || true)
[[ $sites == 0 ]] || { python3 tools/sites.py src/json.clvr; fail "trap sites left"; }
wsites=$(tools/heavy.sh python3 tools/sites.py src/json.clvr --target wasm 2>&1 | grep -c '\.clvr:' || true)
[[ $wsites == 0 ]] || { python3 tools/sites.py src/json.clvr --target wasm; fail "trap sites left (wasm)"; }
# the wasm package (json/ with wasm/'s files, the LLVM route's source): the same obligations
wpkg=$(tools/wasm_pkg.sh)
$C check "$wpkg" > /dev/null
tools/heavy.sh tools/prove.sh "$wpkg" "$OUT/wasm.proofs.json" > "$OUT/wasm-prove.log" 2>&1 \
  || { cat "$OUT/wasm-prove.log"; fail "clever prove (wasm package)"; }
grep '^noabort' "$OUT/wasm-prove.log" | sed -E 's/ +/ /g' | diff -u tests/noabort.expect - \
  || fail "the wasm package's @noabort obligations differ from tests/noabort.expect"
psites=$(tools/heavy.sh python3 tools/sites.py "$wpkg" --target wasm 2>&1 | grep -c '\.clvr:' || true)
[[ $psites == 0 ]] || { python3 tools/sites.py "$wpkg" --target wasm; fail "trap sites left (wasm package)"; }
[[ $(grep -v '^ \*' out/c/clever_json.c | grep -c '__builtin_trap()' || true) == 0 ]] || fail "a trap call in the emitted C"
grep -nE '\bunsafe\b' $(find src wasm -name '*.clvr' | sort) | grep -vE '^[^:]+:[0-9]+:\s*//' && fail "unsafe in src/ or wasm/"
echo "   $laws laws proven$([[ $tested != 0 ]] && echo ", $tested tested"); $(grep -c . tests/noabort.expect) exports @noabort(strict); no trap site"

step "JSONTestSuite"
for mode in validate canon; do
  out/c/cj -f $mode tests/suite/*.json > "$OUT/suite.$mode.txt"
  python3 -I - "$OUT/suite.$mode.txt" tests/suite_i_accept.txt <<'PY' || fail "JSONTestSuite ($mode)"
import sys, os
acc = set(open(sys.argv[2]).read().split())
bad = n = 0
for l in open(sys.argv[1]):
    path, res = l.rstrip("\n").split(" ", 1)
    name = os.path.basename(path)
    ok = res.startswith("OK") and "BADTAPE" not in res
    want = name.startswith("y_") or (name.startswith("i_") and name in acc)
    n += 1
    if ok != want:
        bad += 1
        print("   %s: %s" % (name, res[:80]))
print("   %s: %d cases, %d as expected" % (sys.argv[1].split(".")[-2], n, n - bad))
sys.exit(1 if bad else 0)
PY
done

step "differential"
tools/heavy.sh tools/build_refs.sh > "$OUT/refs.log" 2>&1 || { cat "$OUT/refs.log"; fail "reference build"; }
tools/heavy.sh tools/build_wasm.sh > "$OUT/wasm.log" 2>&1 || { cat "$OUT/wasm.log"; fail "wasm build"; }
command -v wasm-validate > /dev/null && { wasm-validate out/wasm/clever_json.wasm && wasm-validate out/wasm/clever_json.direct.wasm || fail "wasm-validate"; }
W=out/wasm/clever_json.wasm,out/wasm/clever_json.direct.wasm
if [[ $full == 1 ]]; then
  for seed in 1 2 3; do
    tools/heavy.sh python3 tests/difftest.py --n 70000 --seed $seed --san --refs --wasm $W || fail "difftest seed $seed"
  done
else
  tools/heavy.sh python3 tests/difftest.py --n 20000 --seed 1 --san --refs --wasm $W || fail "difftest"
fi

step "dist/ is current"
tools/heavy.sh tools/dist.sh "$OUT/dist" > /dev/null
for f in clever_json.c clever_json.h clever_json.wasm clever_json.simd.wasm; do
  cmp -s "$OUT/dist/$f" "dist/$f" || fail "dist/$f differs from what the sources and this compiler give: run tools/dist.sh"
done
# the committed C compiles on its own and passes the suite (tests/c/cj.c against dist/)
clang -std=c11 -O2 -Wall -Werror -Idist tests/c/cj.c dist/clever_json.c -o "$OUT/cj-dist" 2> "$OUT/dist-cc.log" \
  || { cat "$OUT/dist-cc.log"; fail "dist/clever_json.c does not build cleanly with tests/c/cj.c"; }
rej=$("$OUT/cj-dist" -f canon tests/suite/y_*.json | grep -vc ' OK' || true)
[[ $rej == 0 ]] || fail "the dist/ build rejects $rej y_ cases"
echo "   dist/ regenerates byte for byte and builds with -Wall -Werror"

echo "== ok"
