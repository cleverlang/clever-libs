#!/usr/bin/env bash
# The gate: everything that must hold before a commit (README.md, "Tests").
#
#   tests/run.sh          the fast tier (20,000 differential passwords)
#   tests/run.sh --full   the 100,000-password campaign and longer passphrase runs
#
#  1. obligations: `clever check`; `clever prove` of every file (each law proven, or listed in
#     tests/tested_laws.txt and passing `clever test`); every export `@noabort(strict)`,
#     exactly the lines of tests/noabort.expect; `clever c --require-noabort` leaves no trap
#     site
#  2. soft doubles (src/sf.clvr) against the hardware's IEEE operations
#  3. the C build against zxcvbn's guesses and scores, native and under ASan/UBSan, with the
#     error paths and a corrupted dictionary
#  4. wasm (LLVM route and --direct): every field of zxcvbn 4.4.2's result on generated and
#     common passwords (tests/diff.mjs), the dictionary built from the lists' text equals the
#     prebuilt one, the passphrase generator against an independent reading of its rule
#  5. include/ and data/clever_passwd_* regenerate byte for byte
#
# Needs clang, node, python3, and zxcvbn 4.4.2 (ZXCVBN_DIR, default the bench harness's
# rivals). Heavy steps take the host lock (tools/heavy.sh). Expected values are zxcvbn's
# (or an independent JavaScript reading), never this package's.
set -euo pipefail
cd "$(dirname "$0")/.."
C=tools/clever.sh
OUT=out/test
mkdir -p "$OUT"
full=0; [[ ${1:-} == --full ]] && full=1
fail() { echo "FAIL: $*"; exit 1; }
step() { echo "== $*"; }
ASAN=(-O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=all)
LLVM=${LLVM_BIN:-/opt/homebrew/opt/llvm/bin}

step "obligations"
# The package does not import std, so strict translation validation applies throughout.
export CLEVER_TV=strict
$C check src/api.clvr > /dev/null
for f in src/*.clvr; do
  tools/heavy.sh tools/prove.sh "$f" "$OUT/$(basename "$f" .clvr).proofs.json" > "$OUT/prove.log" 2>&1 \
    || { cat "$OUT/prove.log"; fail "clever prove $f"; }
  if grep -Eq '^(FAILED|failed)|^prove: killed' "$OUT/prove.log"; then cat "$OUT/prove.log"; fail "a proof of $f fails"; fi
  for law in $(grep -E '^unproven' "$OUT/prove.log" | awk '{print $2}'); do
    grep -q "^$f $law\$" tests/tested_laws.txt || fail "$f: law $law is neither proven nor in tests/tested_laws.txt"
  done
  laws=$(grep -c '^proven' "$OUT/prove.log" || true)
  tested=$(grep -c '^unproven' "$OUT/prove.log" || true)
  [[ $f == src/api.clvr ]] && grep '^noabort' "$OUT/prove.log" | sed -E 's/ +/ /g' > "$OUT/noabort.txt"
  if [[ $tested != 0 ]]; then
    $C test "$f" > "$OUT/test.log" 2>&1 || { cat "$OUT/test.log"; fail "clever test $f"; }
    grep -q ' 0 failed' "$OUT/test.log" || { cat "$OUT/test.log"; fail "a tested law of $f fails"; }
  fi
  echo "   $f: $laws laws proven$([[ $tested != 0 ]] && echo ", $tested tested (clever test)")"
done
diff -u tests/noabort.expect "$OUT/noabort.txt" || fail "the @noabort obligations differ from tests/noabort.expect"
$C c src/api.clvr --require-noabort -o "$OUT/passwd.c" > "$OUT/noabort.log" 2>&1 || { python3 tools/sites.py < "$OUT/noabort.log"; cat "$OUT/noabort.log"; fail "--require-noabort"; }
sites=$(python3 tools/sites.py < "$OUT/noabort.log" | wc -l | tr -d ' ')
[[ $sites == 0 ]] || { python3 tools/sites.py < "$OUT/noabort.log"; fail "trap sites left"; }
$C header src/api.clvr -o "$OUT/passwd.h"
echo "   $(wc -l < tests/noabort.expect | tr -d ' ') exports @noabort(strict), proven; no trap site left"

step "soft doubles against the hardware"
clang -O2 -w -I "$OUT" tests/c/sfcheck.c "$OUT/passwd.c" -lm -o "$OUT/sfcheck"
tools/heavy.sh "$OUT/sfcheck" $([[ $full == 1 ]] && echo 10000000 || echo 2000000) | tail -1

step "wasm builds"
PATH="$LLVM:$PATH" CLEVER_WASM_CFLAGS="-O3 -msimd128" $C wasm src/api.clvr --via-c --require-noabort -o "$OUT/passwd.llvm.wasm" > /dev/null
$C wasm src/api.clvr --direct --require-noabort -o "$OUT/passwd.direct.wasm" > /dev/null
if command -v wasm-validate > /dev/null; then
  wasm-validate "$OUT/passwd.llvm.wasm" && wasm-validate "$OUT/passwd.direct.wasm"
fi
for w in "$OUT/passwd.llvm.wasm" "$OUT/passwd.direct.wasm"; do
  node -e 'const m=new WebAssembly.Module(require("fs").readFileSync(process.argv[1])); const i=WebAssembly.Module.imports(m); if (i.length) { console.log("imports:", i); process.exit(1) }' "$w" \
    || fail "$w has imports"
done
echo "   both validate, no imports"

step "differential against zxcvbn 4.4.2"
N=20000; [[ $full == 1 ]] && N=100000
tools/heavy.sh env CASES_OUT="$OUT/cases.txt" node tests/diff.mjs "$OUT/passwd.llvm.wasm" "$N" 20261211 | tail -3
tools/heavy.sh node tests/diff.mjs "$OUT/passwd.direct.wasm" $([[ $full == 1 ]] && echo 20000 || echo 3000) 77 | tail -1
clang -O2 -w -I "$OUT" tests/c/estimate.c "$OUT/passwd.c" -o "$OUT/estimate"
"$OUT/estimate" data/clever_passwd_dict.bin "$OUT/cases.txt"
clang "${ASAN[@]}" -I "$OUT" tests/c/estimate.c "$OUT/passwd.c" -o "$OUT/estimate_asan"
head -n 3000 "$OUT/cases.txt" > "$OUT/cases-asan.txt"
"$OUT/estimate_asan" data/clever_passwd_dict.bin "$OUT/cases-asan.txt" | sed 's/^/   ASan: /'

step "dictionary from text, passphrases"
node tests/build.mjs "$OUT/passwd.direct.wasm"
node tests/build.mjs "$OUT/passwd.llvm.wasm"
node tests/passphrase.mjs "$OUT/passwd.direct.wasm" $([[ $full == 1 ]] && echo 100000 || echo 10000)
node tests/passphrase.mjs "$OUT/passwd.llvm.wasm" 5000

step "include/ and data/ are current"
tools/dist.sh "$OUT/dist" > /dev/null
cmp -s "$OUT/dist/clever_passwd.h" include/clever_passwd.h || fail "include/clever_passwd.h differs from what the sources and this compiler give: run tools/dist.sh"
for f in clever_passwd_lists.txt clever_passwd_dict.bin; do
  cmp -s "$OUT/dist/$f" "data/$f" || fail "data/$f differs from what tools/gen.mjs makes: run tools/dist.sh"
done
cmp -s "$OUT/dist/clever_passwd.direct.wasm" "$OUT/passwd.direct.wasm" || fail "the direct wasm differs between builds"
echo "   include/ and data/ regenerate byte for byte"
echo "== all passed"
