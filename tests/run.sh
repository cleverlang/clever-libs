#!/usr/bin/env bash
# The gate: everything that must hold before a commit (README.md, "Tests").
#
#   tests/run.sh            the fast tier
#   tests/run.sh --full     every window 10..24 in the decoder check, larger inputs and a
#                           longer fuzzing campaign
#
#  1. obligations: `clever check`; `clever prove` of every module (each law proven, or
#     listed in tests/tested_laws.txt and passing `clever test`); every export
#     `@noabort(strict)`, exactly the lines of tests/noabort.expect;
#     `clever c --require-noabort`; no trap site left on C or wasm (tools/sites.py)
#  2. the static dictionary: its SHA-256 is RFC 7932's (Appendix A) and libbrotlicommon's
#  3. decoding: libbrotlienc's streams of the corpus (qualities 0..11, windows, modes)
#     decoded exactly, one byte less of destination failing, every truncation rejected
#  4. encoding: Clever's streams at qualities 0..4, windows 10/16/22/24, decoded by
#     libbrotlidec and by Clever to the input, within the bound, one byte short failing
#     encoder fuzzing (ASan/UBSan): random small-alphabet, run/repeat and mutated-slice inputs
#     at every quality and random windows, decoded by libbrotlidec and Clever to the input
#  5. differential fuzzing under ASan/UBSan: mutated streams, Clever and libbrotlidec agree
#     on accept/reject and on the output
#  6. wasm: `clever wasm` (LLVM) and `clever wasm --direct` against node's zlib
#  7. dist/ regenerates byte for byte
#
# Needs clang, node, python3, Homebrew brotli (libbrotlienc/dec/common 1.2.x). Heavy steps
# take the host lock (tools/heavy.sh). CLEVER_TV=strict: a function the translation
# validator rejects is an error. Expected outputs never come from the code under test:
# they are the inputs themselves and libbrotli's.
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
export PATH="${LLVM_BIN:-/opt/homebrew/opt/llvm/bin}:$PATH"
C=tools/clever.sh
OUT=out/test
mkdir -p "$OUT"
full=0; [[ ${1:-} == --full ]] && full=1
fail() { echo "FAIL: $*"; exit 1; }
step() { echo "== $*"; }
BR=${BROTLI_PREFIX:-/opt/homebrew/opt/brotli}
[[ -f $BR/include/brotli/decode.h ]] || fail "Homebrew brotli not found (set BROTLI_PREFIX)"
CC_BR=(-I "$OUT" -I "$BR/include" -L "$BR/lib" -lbrotlienc -lbrotlidec -lbrotlicommon)
ASAN=(-O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=all)
DICT_SHA=20e42eb1b511c21806d4d227d07e5dd06877d8ce7b3a817f378f313653f35c70

step "obligations"
$C check src/api.clvr > /dev/null
for f in src/*.clvr; do
  tools/heavy.sh tools/prove.sh "$f" "$OUT/$(basename "$f" .clvr).proofs.json" > "$OUT/prove.log" 2>&1 \
    || { cat "$OUT/prove.log"; fail "clever prove $f"; }
  if grep -Eq '^(FAILED|failed)|^prove: killed' "$OUT/prove.log"; then cat "$OUT/prove.log"; fail "a proof of $f fails"; fi
  for law in $(grep -E '^unproven' "$OUT/prove.log" | awk '{print $2}'); do
    grep -q "^$f $law\$" tests/tested_laws.txt || fail "$f: law $law is neither proven nor in tests/tested_laws.txt"
    $C test "$f" --law "$law" --n 20000 > "$OUT/test.log" 2>&1 || { cat "$OUT/test.log"; fail "$f: law $law fails its test"; }
  done
  laws=$(grep -c '^proven' "$OUT/prove.log" || true)
  tested=$(grep -c '^unproven' "$OUT/prove.log" || true)
  [[ $f == src/api.clvr ]] && grep '^noabort' "$OUT/prove.log" | sed -E 's/ +/ /g' > "$OUT/noabort.txt"
  echo "   $f: $laws laws proven$([[ $tested != 0 ]] && echo ", $tested tested")"
done
diff -u tests/noabort.expect "$OUT/noabort.txt" || fail "the @noabort obligations differ from tests/noabort.expect"
$C c src/api.clvr --require-noabort -o "$OUT/brotli.c" > "$OUT/noabort.log" 2>&1 || { cat "$OUT/noabort.log"; fail "--require-noabort"; }
$C header src/api.clvr -o "$OUT/clever_brotli.h"
sites=$(python3 tools/sites.py src/api.clvr 2>&1 | grep -c '^src/' || true)
[[ $sites == 0 ]] || { python3 tools/sites.py src/api.clvr; fail "C trap sites left"; }
wsites=$(python3 tools/sites.py src/api.clvr --target wasm 2>&1 | grep -c '^src/' || true)
[[ $wsites == 0 ]] || { python3 tools/sites.py src/api.clvr --target wasm; fail "wasm trap sites left"; }
echo "   $(wc -l < tests/noabort.expect | tr -d ' ') exports @noabort(strict), proven; no C or wasm trap site left"

step "the static dictionary"
clang -O2 -w tests/c/dictsha.c "$OUT/brotli.c" -I "$OUT" -o "$OUT/dictsha"
ours=$("$OUT/dictsha" | shasum -a 256 | awk '{print $1}')
clang -O2 -w tools/dictdump.c -L "$BR/lib" -lbrotlicommon -o "$OUT/dictdump"
refs=$("$OUT/dictdump" 2> /dev/null | shasum -a 256 | awk '{print $1}')
[[ $ours == "$DICT_SHA" && $refs == "$DICT_SHA" ]] || fail "dictionary SHA-256: ours $ours, libbrotlicommon $refs, RFC 7932 $DICT_SHA"
echo "   122784 bytes, SHA-256 $DICT_SHA (RFC 7932 and libbrotlicommon)"

step "decoding libbrotlienc's streams"
CORPUS="$OUT/corpus-quick"; [[ $full == 1 ]] && CORPUS="$OUT/corpus-full"
if [[ $full == 1 ]]; then python3 -I tests/corpus.py "$CORPUS"; else python3 -I tests/corpus.py "$CORPUS" --quick; fi
clang -O2 -w tests/c/dcheck.c "$OUT/brotli.c" "${CC_BR[@]}" -o "$OUT/dcheck"
if [[ $full == 1 ]]; then tools/heavy.sh "$OUT/dcheck" -a "$CORPUS"/* | tail -1; else tools/heavy.sh "$OUT/dcheck" "$CORPUS"/* | tail -1; fi

step "encoding"
clang -O2 -w tests/c/echeck.c "$OUT/brotli.c" "${CC_BR[@]}" -o "$OUT/echeck"
tools/heavy.sh "$OUT/echeck" "$CORPUS"/* | tail -1
clang "${ASAN[@]}" tests/c/echeck.c "$OUT/brotli.c" "${CC_BR[@]}" -o "$OUT/echeck_asan"
ls "$CORPUS"/* | awk 'NR % 3 == 0' > "$OUT/asan-files.txt"
tools/heavy.sh "$OUT/echeck_asan" $(cat "$OUT/asan-files.txt") | tail -1

step "encoder fuzzing"
clang "${ASAN[@]}" tests/c/efuzz.c "$OUT/brotli.c" "${CC_BR[@]}" -o "$OUT/efuzz"
eruns=20000; [[ $full == 1 ]] && eruns=200000
tools/heavy.sh "$OUT/efuzz" "$(date +%s)" "$eruns" "$CORPUS"/json.txt "$CORPUS"/html.txt "$CORPUS"/utf8.txt "$CORPUS"/text100k.txt | tail -1

step "differential fuzzing (ASan/UBSan)"
clang "${ASAN[@]}" tests/c/dfuzz.c "$OUT/brotli.c" "${CC_BR[@]}" -o "$OUT/dfuzz"
fdir="$OUT/fuzz-$(date +%s)"; mkdir -p "$fdir"
runs=30000; [[ $full == 1 ]] && runs=300000
seeds=("$CORPUS"/json.txt "$CORPUS"/html.txt "$CORPUS"/utf8.txt "$CORPUS"/ls.bin "$CORPUS"/text1k.txt "$CORPUS"/period3to15.bin "$CORPUS"/rand1000.bin)
tools/heavy.sh "$OUT/dfuzz" "$(date +%s)" "$runs" "$fdir" "${seeds[@]}" | tail -1 | tee "$OUT/fuzz.log"
grep -q ' 0 disagreements' "$OUT/fuzz.log" || fail "the fuzzer found disagreements (inputs in $fdir)"
rmdir "$fdir" 2> /dev/null || true

step "wasm: the LLVM route and clever wasm --direct"
$C wasm src/api.clvr --require-noabort -o "$OUT/brotli.llvm.wasm" > /dev/null
$C wasm src/api.clvr --direct --require-noabort -o "$OUT/brotli.direct.wasm" > /dev/null
if command -v wasm2wat > /dev/null; then
  for w in "$OUT/brotli.direct.wasm" "$OUT/brotli.llvm.wasm"; do
    python3 -I tools/wasm_traps.py "$w" > /dev/null || { python3 -I tools/wasm_traps.py "$w"; fail "reachable trap check in $w"; }
  done
fi
ls "$CORPUS"/* | awk 'NR % 2 == 0' > "$OUT/wasm-files.txt"
tools/heavy.sh node --no-maglev tests/wasm/check.mjs "$OUT/brotli.llvm.wasm,$OUT/brotli.direct.wasm" $(cat "$OUT/wasm-files.txt")

step "dist/ is current"
tools/dist.sh "$OUT/dist" > /dev/null
for f in clever_brotli.c clever_brotli.h clever_brotli.wasm clever_brotli.llvm.wasm; do
  cmp -s "$OUT/dist/$f" "dist/$f" || fail "dist/$f differs from what the sources and this compiler give: run tools/dist.sh"
done
echo "   dist/ regenerates byte for byte"
echo "== all passed"
