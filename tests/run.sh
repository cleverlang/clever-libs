#!/usr/bin/env bash
# The gate: everything that must hold before a commit (README.md, "Tests").
#
#   tools/heavy.sh env IN_HEAVY=1 tests/run.sh   the whole gate under one lock (preferred)
#   tests/run.sh            the default tier (~10 minutes once proofs are cached)
#   tests/run.sh --full     the long fuzzing campaign (200,000 runs instead of 20,000)
#
#  1. obligations: `clever check` with strict translation validation; `clever prove` of
#     every file with laws (each law proven, or listed in tests/tested_laws.txt and passing
#     `clever test`); every export `@noabort` (tests/noabort.expect lists them); `clever c`,
#     `clever wasm` (LLVM) and `clever wasm --direct` with --require-noabort; no trap site
#     left in C or wasm except the allocator's `out of memory` (tools/sites.py)
#  2. corpus: tests/js/corpus.mjs (pdf-lib, @cantoo/pdf-lib encryption, hand-written files:
#     inherited attributes, every filter, broken xref, incremental updates, xref streams
#     with predictors) and tests/py/corpus.py (pypdf: merged, compressed, RC4, incremental)
#  3. differential checks (tests/js/check.mjs) of the LLVM and the --direct wasm: page
#     count, every page's size, rotation and text through pdf.js, and pdf-lib's page count,
#     for every input and every output (rewrite 0/1/3/5, reverse, rotate, select +
#     duplicate, merge, AES-256 encrypt opened with the user and the owner password); plus
#     the PDFs of tests/system_pdfs.txt that exist on this host (read in place)
#  4. qpdf --check of the outputs, when qpdf is installed
#  5. fuzzing under ASan/UBSan (tests/c/fuzz.c): mutated corpus files through every export;
#     no crash, every rewrite reopens with its input's page count
#  6. dist/ regenerates byte for byte (tools/dist.sh)
#
# Needs clang, node (rivals in ../bench-clevertools/rivals), python3 with pypdf.
# Expected values never come from the code under test: they are pdf.js's and pdf-lib's.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="/opt/homebrew/opt/llvm/bin:$PATH"
C=tools/clever.sh
OLDPWD_ROOT=$(pwd)
OUT=out/test
mkdir -p "$OUT"
full=0; [[ ${1:-} == --full ]] && full=1
fail() { echo "FAIL: $*"; exit 1; }
step() { echo "== $*"; }
ASAN=(-O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=all)

step "obligations"
CLEVER_TV=strict $C check src/api.clvr > /dev/null
for f in $(grep -l '^law ' src/*.clvr); do
  tools/heavy.sh tools/prove.sh "$f" "$OUT/$(basename "$f" .clvr).proofs.json" > "$OUT/prove.log" 2>&1 \
    || { cat "$OUT/prove.log"; fail "clever prove $f"; }
  if grep -Eq '^(FAILED|failed)|^prove: killed' "$OUT/prove.log"; then cat "$OUT/prove.log"; fail "a proof of $f fails"; fi
  for law in $(grep -E '^unproven' "$OUT/prove.log" | awk '{print $2}'); do
    grep -q "^$f $law\$" tests/tested_laws.txt || fail "$f: law $law is neither proven nor in tests/tested_laws.txt"
    $C test "$f" --law "$law" --n 20000 > "$OUT/test.log" 2>&1 || { cat "$OUT/test.log"; fail "$f: law $law fails its test"; }
  done
  echo "   $f: $(grep -c '^proven' "$OUT/prove.log" || true) laws proven, $(grep -c '^unproven' "$OUT/prove.log" || true) tested"
done
awk '/^export fun/ { if (prev ~ /^@noabort/) { n = $3; sub(/\(.*/, "", n); print n, substr(prev, 2) } } { prev = $0 }' \
  src/api.clvr > "$OUT/noabort.txt"
diff -u tests/noabort.expect "$OUT/noabort.txt" || fail "the @noabort exports differ from tests/noabort.expect"
[[ $(grep -c '^export fun' src/api.clvr) == $(wc -l < tests/noabort.expect | tr -d ' ') ]] || fail "an export is not @noabort"
# the non-strict exports: build a copy with every export @noabort(strict) and require that
# allocation is the only thing strict rejects (no recursion / stack check point, no host call)
rm -rf "$OUT/strictprobe"; mkdir -p "$OUT/strictprobe"; cp -R src clever.toml "$OUT/strictprobe/"
sed -i.bak -E 's/^@noabort$/@noabort(strict)/' "$OUT/strictprobe/src/api.clvr"
(cd "$OUT/strictprobe/src" && "$OLDPWD_ROOT/tools/clever.sh" c api.clvr --require-noabort -o ../probe.c) > "$OUT/strict.log" 2>&1 || true
nplain=$(grep -c ' noabort$' tests/noabort.expect)
[[ $(grep -c 'FAILED (strict: allocates: yes, check points: 0, host calls: 0)' "$OUT/strict.log") == "$nplain" ]] \
  && ! grep 'FAILED' "$OUT/strict.log" | grep -vq 'strict: allocates: yes, check points: 0, host calls: 0' \
  || { cat "$OUT/strict.log"; fail "a non-strict export fails strict for a reason other than allocation"; }
CLEVER_TV=strict $C c src/api.clvr --require-noabort -o "$OUT/pdf.c" > "$OUT/noabort.log" 2>&1 || { cat "$OUT/noabort.log"; fail "C --require-noabort"; }
$C header src/api.clvr -o "$OUT/pdf.h"
CLEVER_WASM_CFLAGS="-O3 -msimd128" $C wasm src/api.clvr --require-noabort -o "$OUT/pdf.wasm" > "$OUT/noabort.log" 2>&1 || { cat "$OUT/noabort.log"; fail "LLVM wasm --require-noabort"; }
$C wasm src/api.clvr --direct --require-noabort -o "$OUT/pdf.direct.wasm" > "$OUT/noabort.log" 2>&1 || { cat "$OUT/noabort.log"; fail "direct wasm --require-noabort"; }
for t in c wasm; do
  left=$(python3 tools/sites.py src/api.clvr --target $t 2>&1 | grep '^?\|^src/' | grep -vc 'kept: memory' || true)
  [[ $left == 0 ]] || { python3 tools/sites.py src/api.clvr --target $t; fail "$t trap sites left"; }
done
grep -c '^\s*unsafe' src/*.clvr | grep -v ':0$' && fail "unsafe code" || true
echo "   $(wc -l < tests/noabort.expect | tr -d ' ') exports @noabort ($(grep -c 'strict' tests/noabort.expect) strict; the rest fail strict only on allocation); C and both wasm builds --require-noabort; only the allocator's out-of-memory site left"

step "corpus (pdf-lib, @cantoo/pdf-lib, hand-written, pypdf)"
rm -rf "$OUT/corpus"
node tests/js/corpus.mjs "$OUT/corpus" > /dev/null
python3 tests/py/corpus.py "$OUT/corpus"

step "differential checks against pdf.js and pdf-lib"
node tests/js/check.mjs "$OUT/pdf.wasm" "$OUT/corpus" tests/system_pdfs.txt > "$OUT/check.log" 2>&1 || { grep -v '^ok' "$OUT/check.log"; fail "check (LLVM wasm)"; }
echo "   LLVM wasm:   $(tail -1 "$OUT/check.log")"
node tests/js/check.mjs "$OUT/pdf.direct.wasm" "$OUT/corpus" > "$OUT/check.log" 2>&1 || { grep -v '^ok' "$OUT/check.log"; fail "check (direct wasm)"; }
echo "   direct wasm: $(tail -1 "$OUT/check.log")"

if command -v qpdf > /dev/null; then
  step "qpdf --check of rewritten files"
  node tests/js/qpdf_outputs.mjs "$OUT/pdf.wasm" "$OUT/corpus" "$OUT/qpdf"
  for f in "$OUT"/qpdf/*.pdf; do qpdf --check "$f" > /dev/null 2>&1 || fail "qpdf --check $f"; done
else
  echo "== qpdf not installed: skipped"
fi

step "fuzzing under ASan/UBSan"
clang "${ASAN[@]}" -I "$OUT" tests/c/fuzz.c "$OUT/pdf.c" -o "$OUT/fuzz"
seeds=$(ls "$PWD/$OUT"/corpus/*.pdf | grep -v 'pdflib-120')
runs=20000; [[ $full == 1 ]] && runs=200000
for s in 1 2 3 4; do
  (cd "$OUT" && ./fuzz $s $((runs / 4)) $seeds) > "$OUT/fuzz.log" 2>&1 || { tail -20 "$OUT/fuzz.log"; fail "fuzzing (seed $s; failing inputs in $OUT/fuzz-fail-*.pdf)"; }
  echo "   seed $s: $(tail -1 "$OUT/fuzz.log")"
done

step "dist/ is current"
tools/dist.sh "$OUT/dist" > /dev/null
for f in clever_pdf.c clever_pdf.h clever_pdf.wasm clever_pdf.direct.wasm; do
  cmp -s "dist/$f" "$OUT/dist/$f" || fail "dist/$f is stale (run tools/dist.sh)"
done
echo "PASS"
