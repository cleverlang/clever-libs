#!/usr/bin/env bash
# The gate: everything that must hold before a commit (README.md, "Tests").
#
#   tests/run.sh            the fast tier: about a minute once proofs are cached
#   tests/run.sh --full     a larger corpus (every level, MiB inputs) and longer fuzzing
#
#  1. obligations: `clever check`; `clever prove` of every module (laws proven, cached in
#     out/prove-cache) and of the API (`@noabort` on every decoder export, strict where
#     it says so); `clever c --require-noabort`; no trap site left (tools/sites.py)
#  2. the predefined FSE tables against tests/vectors (interpreter)
#  3. C: the corpus (tests/corpus.py, frames from /opt/homebrew/bin/zstd and hand-built
#     ones) decoded exactly by libzstd and by Clever, at -O2 and under ASan/UBSan, into
#     exact-size buffers, and failing one byte short
#  4. differential fuzzing against libzstd under ASan/UBSan
#  5. wasm: the corpus through `clever wasm` (LLVM) and `clever wasm --direct`
#
# Needs clang, node, python3; libzstd and the zstd CLI (Homebrew): without them the
# sections that need them are skipped with a note. Heavy steps take the host lock
# (tools/heavy.sh). CLEVER_TV=strict: a function the translation validator rejects is an error.
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
C=tools/clever.sh
OUT=out/test
mkdir -p "$OUT"
full=0; [[ ${1:-} == --full ]] && full=1
fail() { echo "FAIL: $*"; exit 1; }
step() { echo "== $*"; }
ZSTD_INC=${ZSTD_INC:-/opt/homebrew/include}
ZSTD_LIB=${ZSTD_LIB:-/opt/homebrew/lib}
have_zstd=1
[[ -f $ZSTD_INC/zstd.h && -x ${ZSTD:-/opt/homebrew/bin/zstd} ]] || have_zstd=0

step "obligations"
$C check zstd/zstd.clv > /dev/null
for f in zstd/*.clv; do
  tools/heavy.sh tools/prove.sh "$f" "$OUT/$(basename "$f" .clv).proofs.json" > "$OUT/prove.log" 2>&1 \
    || { cat "$OUT/prove.log"; fail "clever prove $f"; }
  if grep -Eq '^(FAILED|failed|unproven)' "$OUT/prove.log"; then cat "$OUT/prove.log"; fail "a law of $f is not proven"; fi
  grep -E '^noabort' "$OUT/prove.log" | grep -v proven && fail "a @noabort obligation of $f failed"
  laws=$(grep -c '^proven' "$OUT/prove.log" || true)
  echo "   $f: $laws laws proven"
done
# the obligations of the API, exactly: a dropped `@noabort` or a weakened one fails
grep '^noabort' "$OUT/prove.log" | sed -E 's/ +/ /g' | diff -u tests/noabort.expect - || fail "the @noabort obligations differ from tests/noabort.expect"
$C c zstd/zstd.clv --require-noabort -o "$OUT/zstd.c" > "$OUT/noabort.log" 2>&1 || { cat "$OUT/noabort.log"; fail "--require-noabort"; }
sites=$(python3 tools/sites.py zstd/zstd.clv 2>&1 | grep -v '^?:0:0  out' | grep -c '^zstd/' || true)
[[ $sites == 0 ]] || { python3 tools/sites.py zstd/zstd.clv; fail "trap sites left in the decoder"; }
echo "   every decoder export @noabort (the workspace entry strict); no trap site left"

step "predefined FSE tables"
python3 -I tests/check_tables.py

$C header zstd/zstd.clv -o "$OUT/zstd_clever.h"
if [[ $have_zstd == 0 ]]; then
  echo "== skipped: the C, fuzz and wasm sections need libzstd and the zstd CLI"; exit 0
fi

step "corpus"
if [[ $full == 1 ]]; then python3 -I tests/corpus.py "$OUT/corpus"; else python3 -I tests/corpus.py "$OUT/corpus" --quick; fi
CC_ZSTD=(-I "$OUT" -I "$ZSTD_INC" -L "$ZSTD_LIB" -lzstd)

step "C: exact decoding, -O2 and ASan/UBSan"
clang -O2 -w tests/c/dcheck.c "$OUT/zstd.c" "${CC_ZSTD[@]}" -o "$OUT/dcheck"
"$OUT/dcheck" -q -e "$OUT/corpus/expect" "$OUT"/corpus/zst/*.zst | tail -1
clang -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=undefined tests/c/dcheck.c "$OUT/zstd.c" "${CC_ZSTD[@]}" -o "$OUT/dcheck_asan"
"$OUT/dcheck_asan" -q -e "$OUT/corpus/expect" "$OUT"/corpus/zst/*.zst | tail -1

step "differential fuzzing against libzstd (ASan/UBSan)"
clang -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=undefined tests/c/dfuzz.c "$OUT/zstd.c" "${CC_ZSTD[@]}" -o "$OUT/dfuzz"
iters=20000; [[ $full == 1 ]] && iters=400000
fdir="$OUT/fuzz-$(date +%s)"; mkdir -p "$fdir"
ls "$OUT"/corpus/zst/*.zst | awk 'NR % 3 == 0' > "$OUT/fuzz-seeds.txt"
tools/heavy.sh "$OUT/dfuzz" 1 "$iters" "$fdir" $(cat "$OUT/fuzz-seeds.txt") | tail -1
# every input only Clever rejects must fail one of the RFC rules Clever enforces exactly
python3 -I tests/triage.py "$fdir"

step "wasm: LLVM route and clever wasm --direct"
$C wasm zstd/zstd.clv -o "$OUT/zstd.llvm.wasm"
$C wasm zstd/zstd.clv --direct -o "$OUT/zstd.direct.wasm"
command -v wasm-validate > /dev/null && wasm-validate "$OUT/zstd.direct.wasm"
node tests/wasm/dcheck.mjs "$OUT/corpus/expect" "$OUT/zstd.llvm.wasm,$OUT/zstd.direct.wasm" "$OUT"/corpus/zst/*.zst
echo "== all passed"
