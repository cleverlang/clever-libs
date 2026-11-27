#!/usr/bin/env bash
# The gate: everything that must hold before a commit (README.md, "Tests").
#
#   tests/run.sh            the fast tier (a few minutes once proofs are cached)
#   tests/run.sh --full     the large corpus and 500,000+ differential fuzz runs per decoder
#
#  1. obligations: `clever check`; `clever prove` of every module (laws proven, cached in
#     out/prove-cache) and of the API (the @noabort obligations exactly as
#     tests/noabort.expect); `clever c --require-noabort`; no trap site left on either
#     target (tools/sites.py)
#  2. XXH32 against xxhsum's published vectors and a model (tests/check_xxh32.py)
#  3. blocks (tests/c/bcheck.c, -O2 and ASan/UBSan): the fast compressor and LZ4-HC give
#     liblz4's bytes at every acceleration and level, every block decodes through
#     Clever, liblz4 and lz4_flex, exact-size and one byte short
#  4. frames (tests/c/fcheck.c): every corpus frame (the lz4 CLI's and hand-built ones)
#     decodes to its content exactly, fails one byte short, as LZ4F_decompress; Clever's
#     frames decode through LZ4F, lz4_flex and Clever, pass `lz4 -t`, do not depend on
#     the workspace's contents; the C ABI's boundary cases (tests/c/edges.c)
#  5. differential fuzzing of both decoders against liblz4 under ASan/UBSan
#     (tests/c/dfuzz.c): no wrong verdict, no crash; every input only Clever rejects has
#     an offset of 0 (tests/c/triage.c)
#  6. wasm: the LLVM route and `clever wasm --direct` decode the corpus, give the native
#     bytes for every encoder, and agree with native Clever on fuzzed inputs
#     (tests/wasm/wcheck.mjs, tests/wasm/wfuzz.mjs)
#  7. the drop-in files in dist/ are what tools/dist.sh makes of the sources now, and
#     tests/unit/clever.lock (the lz4 package's trust surface) is current
#
# Needs clang, node, python3, cargo; liblz4 and the lz4 CLI (Homebrew). Heavy steps take
# the host lock (tools/heavy.sh). CLEVER_TV=strict: a function the translation validator
# rejects is an error. Expected outputs never come from the code under test: they are the
# corpus inputs, liblz4, the lz4 CLI and the models in tests/.
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
C=tools/clever.sh
OUT=out/test
mkdir -p "$OUT"
full=0; [[ ${1:-} == --full ]] && full=1
fail() { echo "FAIL: $*"; exit 1; }
step() { echo "== $*"; }
LZ4_INC=${LZ4_INC:-/opt/homebrew/include}
LZ4_LIB=${LZ4_LIB:-/opt/homebrew/lib}
LZ4=${LZ4:-/opt/homebrew/bin/lz4}
[[ -f $LZ4_INC/lz4frame.h && -x $LZ4 ]] || fail "liblz4 and the lz4 CLI are needed (brew install lz4)"

step "obligations"
$C check src/api.clvr > /dev/null
for f in src/*.clvr; do
  tools/heavy.sh tools/prove.sh "$f" "$OUT/$(basename "$f" .clvr).proofs.json" > "$OUT/prove.log" 2>&1 \
    || { cat "$OUT/prove.log"; fail "clever prove $f"; }
  if grep -Eq '^(FAILED|failed|unproven)' "$OUT/prove.log"; then cat "$OUT/prove.log"; fail "a law of $f is not proven"; fi
  grep -E '^noabort' "$OUT/prove.log" | grep -v proven && fail "a @noabort obligation of $f failed"
  laws=$(grep -c '^proven' "$OUT/prove.log" || true)
  [[ $laws == 0 ]] || echo "   $f: $laws laws proven"
done
# the obligations of the API, exactly: a dropped `@noabort` or a weakened one fails
tools/heavy.sh tools/prove.sh src/api.clvr "$OUT/api.proofs.json" > "$OUT/prove.log" 2>&1 || { cat "$OUT/prove.log"; fail "clever prove src/api.clvr"; }
grep '^noabort' "$OUT/prove.log" | sed -E 's/ +/ /g' | diff -u tests/noabort.expect - || fail "the @noabort obligations differ from tests/noabort.expect"
$C c src/api.clvr --require-noabort -o "$OUT/lz4.c" > "$OUT/noabort.log" 2>&1 || { cat "$OUT/noabort.log"; fail "--require-noabort"; }
for target in c wasm; do
  sites=$(python3 tools/sites.py src/api.clvr --target $target 2>&1 | grep -c '^src/' || true)
  [[ $sites == 0 ]] || { python3 tools/sites.py src/api.clvr --target $target; fail "trap sites left ($target)"; }
done
echo "   every export @noabort(strict); no trap site left on C or wasm"

$C header src/api.clvr -o "$OUT/clever_lz4.h"
$C c tests/unit/unit.clvr -o "$OUT/unit.c" > /dev/null
$C header tests/unit/unit.clvr -o "$OUT/unit.h"
clang -O1 -g -w -I "$OUT" tests/c/triage.c "$OUT/unit.c" "$OUT/lz4.c" -o "$OUT/triage"

step "XXH32"
python3 -I tests/check_xxh32.py "$OUT/triage"

step "corpus"
CORPUS="$OUT/corpus-quick"; [[ $full == 1 ]] && CORPUS="$OUT/corpus-full"
if [[ ! -d $CORPUS/lz4 ]]; then
  if [[ $full == 1 ]]; then python3 -I tests/corpus.py "$CORPUS"; else python3 -I tests/corpus.py "$CORPUS" --quick; fi
fi
bench/rust/build.sh out/rust > /dev/null
REFS=(-I "$OUT" -I bench/rust -I "$LZ4_INC" -L "$LZ4_LIB" -llz4 out/rust/lz4flex.o out/rust/lz4flexu.o)
ASAN=(-O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=undefined)

step "blocks: byte for byte liblz4, every decoder, -O2 and ASan/UBSan"
clang -O2 -w tests/c/bcheck.c "$OUT/lz4.c" "${REFS[@]}" -o "$OUT/bcheck"
clang "${ASAN[@]}" tests/c/bcheck.c "$OUT/lz4.c" "${REFS[@]}" -o "$OUT/bcheck_asan"
tools/heavy.sh "$OUT/bcheck" "$CORPUS"/raw/* | tail -1
ls "$CORPUS"/raw/* | awk 'NR % 4 == 0' > "$OUT/asan-raws.txt"
tools/heavy.sh "$OUT/bcheck_asan" $(cat "$OUT/asan-raws.txt") | tail -1

step "frames: the corpus, Clever's frames, lz4 -t, the C ABI's edges"
clang -O2 -w tests/c/fcheck.c "$OUT/lz4.c" "${REFS[@]}" -o "$OUT/fcheck"
clang "${ASAN[@]}" tests/c/fcheck.c "$OUT/lz4.c" "${REFS[@]}" -o "$OUT/fcheck_asan"
"$OUT/fcheck" -e "$CORPUS/expect" "$CORPUS"/lz4/*.lz4 | tail -1
"$OUT/fcheck_asan" -e "$CORPUS/expect" "$CORPUS"/lz4/*.lz4 | tail -1
edir="$OUT/enc-$(date +%s)"; mkdir -p "$edir"
ls "$CORPUS"/raw/* | awk 'NR % 9 == 0' > "$OUT/enc-raws.txt"
tools/heavy.sh "$OUT/fcheck" -w "$edir" $(cat "$OUT/enc-raws.txt") | tail -1
"$LZ4" -t -m -q "$edir"/*.lz4 && echo "lz4 -t: $(ls "$edir" | wc -l | tr -d ' ') frames"
clang -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=all tests/c/edges.c "$OUT/lz4.c" -I "$OUT" -I "$LZ4_INC" -L "$LZ4_LIB" -llz4 -o "$OUT/edges"
"$OUT/edges" | tail -1

step "differential fuzzing against liblz4 (ASan/UBSan)"
clang "${ASAN[@]}" tests/c/dfuzz.c "$OUT/lz4.c" "${REFS[@]}" -o "$OUT/dfuzz"
iters=20000; [[ $full == 1 ]] && iters=300000
fdir="$OUT/fuzz-$(date +%s)"; mkdir -p "$fdir/block" "$fdir/frame"
ls "$CORPUS"/raw/* | awk 'NR % 3 == 0' > "$OUT/fuzz-raws.txt"
ls "$CORPUS"/lz4/*.lz4 | awk 'NR % 11 == 0' > "$OUT/fuzz-frames.txt"
tools/heavy.sh "$OUT/dfuzz" block 1 "$iters" "$fdir/block" $(cat "$OUT/fuzz-raws.txt") | tail -1
tools/heavy.sh "$OUT/dfuzz" frame 1 "$iters" "$fdir/frame" $(cat "$OUT/fuzz-frames.txt") | tail -1
[[ ! -e $fdir/block/reference-crash.bin && ! -e $fdir/frame/reference-crash.bin ]] || fail "a reference decoder crashed: quarantine the input (README, responsible disclosure)"
for mode in block frame; do
  if ls "$fdir/$mode"/stricter-* > /dev/null 2>&1; then "$OUT/triage" $mode "$fdir/$mode"/stricter-* | tail -1; fi
done

step "wasm: the LLVM route and clever wasm --direct"
$C wasm src/api.clvr --require-noabort -o "$OUT/lz4.llvm.wasm"
$C wasm src/api.clvr --require-noabort --direct -o "$OUT/lz4.direct.wasm"
command -v wasm-validate > /dev/null && wasm-validate "$OUT/lz4.direct.wasm"
python3 -I tools/wasm_traps.py "$OUT/lz4.direct.wasm"
clang -O2 -w tests/c/natenc.c "$OUT/lz4.c" -I "$OUT" -I "$LZ4_INC" -L "$LZ4_LIB" -llz4 -o "$OUT/natenc"
clang -O2 -w tests/c/replay.c "$OUT/lz4.c" -I "$OUT" -I "$LZ4_INC" -L "$LZ4_LIB" -llz4 -o "$OUT/replay"
rdir="$OUT/refs"; mkdir -p "$rdir"
"$OUT/natenc" "$rdir" $(cat "$OUT/enc-raws.txt")
node --no-maglev tests/wasm/wcheck.mjs "$OUT/lz4.llvm.wasm,$OUT/lz4.direct.wasm" "$CORPUS/expect" "$rdir" "$CORPUS"/lz4/*.lz4 -- $(cat "$OUT/enc-raws.txt")
witers=40000; [[ $full == 1 ]] && witers=500000
wdir="$OUT/wfuzz"; mkdir -p "$wdir"
tools/heavy.sh node --no-maglev tests/wasm/wfuzz.mjs 1 "$witers" "$OUT/replay" "$OUT/lz4.llvm.wasm,$OUT/lz4.direct.wasm" "$wdir" \
  $(awk 'NR % 3 == 0' "$OUT/fuzz-raws.txt") -- $(cat "$OUT/fuzz-frames.txt") 2>/dev/null | tail -1

step "dist/ and clever.lock are current"
tools/dist.sh "$OUT/dist" > /dev/null
for f in clever_lz4.c clever_lz4.h clever_lz4.wasm; do
  cmp -s "$OUT/dist/$f" "dist/$f" || fail "dist/$f differs from what the sources and this compiler give: run tools/dist.sh"
done
# a rebuilt compiler changes only the toolchain line: a note, not a failure (the lz4
# package's surface itself must match)
if ! $C lock tests/unit > "$OUT/lock.log" 2>&1; then
  grep -qv '^toolchain:' "$OUT/lock.log" && { cat "$OUT/lock.log"; fail "clever.lock differs from the lz4 package: review, then clever lock tests/unit --accept"; }
  echo "   note: the compiler differs from the one clever.lock was accepted with"
fi
echo "   dist/ regenerates byte for byte; tests/unit/clever.lock's lz4 surface matches"
echo "== all passed"
