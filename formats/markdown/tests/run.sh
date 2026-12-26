#!/usr/bin/env bash
# The gate: everything that must hold before a commit (README.md, "Tests").
#
#   tests/run.sh          everything below (a few minutes once proofs are cached)
#   tests/run.sh --full   larger fuzzing campaigns
#
#  1. obligations: `clever check`; `clever prove` of every module (each law proven, or listed
#     in tests/tested_laws.txt and passing `clever test`); every export @noabort(strict),
#     exactly the lines of tests/noabort.expect; `clever c --require-noabort`; no C or wasm
#     trap site left (tools/sites.py)
#  2. wasm: `clever wasm` (LLVM, -O3 -msimd128) and `clever wasm --direct`, validated, no
#     trap check reachable from an export (tools/wasm_traps.py)
#  3. the CommonMark spec (commonmark-spec 0.31.2, 652 examples): byte for byte
#     commonmark.js 0.31.2's HTML and the spec's, both wasm builds
#  4. GFM: the extension examples of the GFM spec (24) and tests/gfm-extra.txt exactly; all 672 GFM spec examples in
#     GFM mode, the only differences those of tests/gfm-known-diffs.txt
#  5. differential fuzzing against commonmark.js (both builds; GFM mode where no extension
#     applies); safe mode (no raw tag, no unsafe URL, equal to commonmark.js's safe mode
#     where comparable)
#  6. linear time: cmark's pathological inputs at 1x and 10x size
#  7. the buffer contract (exact output size, ERR_OUT/needed, small workspace/arena, guards)
#  8. native C under ASan/UBSan: random bytes, fragments, deep nesting, every flag
#  9. include/ regenerates byte for byte
#
# Needs clang, node, python3, wabt, and commonmark@0.31.2 + commonmark-spec in $RIVALS
# (default: the bench-clevertools rivals). Expected outputs never come from the code under
# test: they are commonmark.js's, the specs', and properties of the output.
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
export PATH="/opt/homebrew/opt/llvm/bin:$PATH"
C=tools/clever.sh
OUT=out/test
mkdir -p "$OUT"
full=0; [[ ${1:-} == --full ]] && full=1
fail() { echo "FAIL: $*"; exit 1; }
step() { echo "== $*"; }
ASAN=(-O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=all)

step "obligations"
$C check src/api.clvr > /dev/null
for f in src/laws.clvr; do
  tools/heavy.sh tools/prove.sh "$f" "$OUT/$(basename "$f" .clvr).proofs.json" > "$OUT/prove.log" 2>&1 \
    || { cat "$OUT/prove.log"; fail "clever prove $f"; }
  if grep -Eq '^(FAILED|failed)|^prove: killed' "$OUT/prove.log"; then cat "$OUT/prove.log"; fail "a proof of $f fails"; fi
  for law in $(grep -E '^unproven' "$OUT/prove.log" | awk '{print $2}'); do
    grep -q "^$f $law\$" tests/tested_laws.txt || fail "$f: law $law is neither proven nor in tests/tested_laws.txt"
    $C test "$f" --law "$law" --n 2000 > "$OUT/test.log" 2>&1 || { cat "$OUT/test.log"; fail "$f: law $law fails its test"; }
  done
  echo "   $f: $(grep -c '^proven' "$OUT/prove.log" || true) laws proven, $(grep -c '^unproven' "$OUT/prove.log" || true) tested"
done
tools/heavy.sh tools/prove.sh src/api.clvr "$OUT/api.proofs.json" > "$OUT/prove.log" 2>&1 || { cat "$OUT/prove.log"; fail "clever prove src/api.clvr"; }
grep '^noabort' "$OUT/prove.log" | sed -E 's/ +/ /g' > "$OUT/noabort.txt"
diff -u tests/noabort.expect "$OUT/noabort.txt" || fail "the @noabort obligations differ from tests/noabort.expect"
$C c src/api.clvr --require-noabort -o "$OUT/md.c" > "$OUT/noabort.log" 2>&1 || { cat "$OUT/noabort.log"; fail "--require-noabort"; }
$C header src/api.clvr -o "$OUT/md.h"
sites=$(python3 tools/sites.py src/api.clvr 2>&1 | grep -c '^src/' || true)
[[ $sites == 0 ]] || { python3 tools/sites.py src/api.clvr; fail "C trap sites left"; }
wsites=$(python3 tools/sites.py src/api.clvr --target wasm 2>&1 | grep -c '^src/' || true)
[[ $wsites == 0 ]] || { python3 tools/sites.py src/api.clvr --target wasm; fail "wasm trap sites left"; }
echo "   $(wc -l < tests/noabort.expect | tr -d ' ') exports @noabort(strict), proven; no C or wasm trap site left"

step "wasm: the LLVM route and clever wasm --direct"
CLEVER_WASM_CFLAGS="-O3 -msimd128" $C wasm src/api.clvr --require-noabort -o "$OUT/md.llvm.wasm" > /dev/null
$C wasm src/api.clvr --direct --require-noabort -o "$OUT/md.direct.wasm" > /dev/null
for w in "$OUT/md.llvm.wasm" "$OUT/md.direct.wasm"; do
  wasm-validate "$w" || fail "wasm-validate $w"
  python3 -I tools/wasm_traps.py "$w" > /dev/null || { python3 -I tools/wasm_traps.py "$w"; fail "reachable trap check in $w"; }
done
W=("$OUT/md.llvm.wasm" "$OUT/md.direct.wasm")
echo "   both valid, no trap check reachable from an export"

step "CommonMark spec and GFM"
node tests/js/spec.mjs "${W[@]}" --gfm-spec tests/gfm-spec.txt
node tests/js/spec.mjs "${W[@]}" --gfm-spec tests/gfm-extra.txt | grep GFM
for w in "${W[@]}"; do node tests/js/gfm-all.mjs "$w"; done

step "differential fuzzing and safe mode"
nf=30000; ns=10000; [[ $full == 1 ]] && { nf=300000; ns=100000; }
seed=$(date +%s)
for w in "${W[@]}"; do node tests/js/fuzz.mjs "$w" "$nf" "$seed"; node tests/js/safe.mjs "$w" "$ns" "$seed"; done

step "linear time (pathological inputs)"
tools/heavy.sh node tests/js/pathological.mjs "$OUT/md.llvm.wasm" > "$OUT/patho.md" || { cat "$OUT/patho.md"; fail "pathological"; }
echo "   $(grep -c '^| [a-zA-Z]' "$OUT/patho.md" | tr -d ' ') cases linear (out/test/patho.md)"

step "buffer contract"
for w in "${W[@]}"; do node tests/js/buffers.mjs "$w"; done

step "native C under ASan/UBSan"
na=300; [[ $full == 1 ]] && na=3000
python3 -I tests/c/asan_corpus.py "$OUT/asan" "$na" "$seed"
clang "${ASAN[@]}" -I "$OUT" tests/c/runall.c "$OUT/md.c" -o "$OUT/runall_asan"
for fl in 0 1 2 3 7; do "$OUT/runall_asan" "$fl" "$OUT"/asan/*.md; done

step "include/ is current"
rm -rf "$OUT/dist" && tools/dist.sh "$OUT/dist" > /dev/null
cmp -s "$OUT/dist/clever_markdown.h" include/clever_markdown.h || fail "include/clever_markdown.h is stale (run tools/dist.sh)"
echo "   include/ regenerates byte for byte"
echo "ALL PASSED"
