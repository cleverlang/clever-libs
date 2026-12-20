#!/usr/bin/env bash
# The gate: everything that must hold before a commit (README.md, "Tests").
#
#   tests/run.sh            the fast tier: about a minute once proofs are cached
#   tests/run.sh --full     a larger corpus (every level, MiB inputs) and longer fuzzing
#
#  1. obligations: `clever check`; src/parsers_fixed.clvr is what tools/gen_parsers.py makes
#     of compress.clvr; `clever prove` of every module (laws proven, cached in
#     out/prove-cache) and of the API (`@noabort` on every decoder export, strict where
#     it says so); `clever c --require-noabort`; no trap site left (tools/sites.py), on
#     the C and the wasm target
#  2. the predefined FSE tables against tests/vectors (interpreter); the encoder's sequence
#     codes against a model; the corpus exercises every RFC feature (tests/walk.py)
#  3. C: the corpus (tests/corpus.py, frames from /opt/homebrew/bin/zstd and hand-built
#     ones) decoded exactly by libzstd and by Clever, at -O2 and under ASan/UBSan, into
#     exact-size buffers, and failing one byte short; the C ABI's boundary cases
#     (tests/c/edges.c: empty and NULL buffers, capacity 0 and the bound, short workspaces,
#     truncated frames, levels out of range)
#  4. differential fuzzing against libzstd under ASan/UBSan
#  5. the encoder: every corpus input at levels 1..19 decodes exactly through Clever's decoder,
#     ZSTD_decompress (exact and large capacity) and ZSTD_decompressStream; output
#     independent of the workspace's contents, within the bound, failing one byte short;
#     `zstd -t` on the frames; ASan/UBSan; no offset beyond the frame's window
#     (tests/window.py). --full: the two-symbol Huffman path forced on every section gives
#     the same outputs and verdicts as the normal build
#  6. wasm: the corpus through `clever wasm` (LLVM) and `clever wasm --direct`; the encoder
#     there gives byte-identical frames to native C; the allocating entries run there too
#  7. the drop-in files in dist/ are what tools/dist.sh makes of the sources now, and
#     clever.lock (tests/unit's pin of the zstd package's trust surface) is current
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
$C check src/zstd.clvr > /dev/null
python3 -I tools/gen_parsers.py --check > /dev/null || fail "src/parsers_fixed.clvr is stale: run tools/gen_parsers.py"
for f in src/*.clvr; do
  tools/heavy.sh tools/prove.sh "$f" "$OUT/$(basename "$f" .clvr).proofs.json" > "$OUT/prove.log" 2>&1 \
    || { cat "$OUT/prove.log"; fail "clever prove $f"; }
  if grep -Eq '^(FAILED|failed)' "$OUT/prove.log"; then cat "$OUT/prove.log"; fail "a proof of $f fails"; fi
  # Dependency locks in 0.5 can record this imported law as claimed.
  # Require the kernel result from the defining module directly.
  if [[ $f == src/bitstream.clvr ]]; then
    grep -Eq '^proven .*highbit_spec ' "$OUT/prove.log" || fail "highbit_spec proof missing"
  fi
  # a law without a proof must be listed as tested, and its property test must pass
  for law in $(grep -E '^unproven' "$OUT/prove.log" | awk '{print $2}'); do
    grep -q "^$f $law\$" tests/tested_laws.txt || fail "$f: law $law is not proven and not in tests/tested_laws.txt"
    $C test "$f" --law "$law" --n 20000 > "$OUT/test.log" 2>&1 || { cat "$OUT/test.log"; fail "$f: law $law fails its test"; }
  done
  grep -E '^noabort' "$OUT/prove.log" | grep -v proven && fail "a @noabort obligation of $f failed"
  laws=$(grep -c '^proven' "$OUT/prove.log" || true)
  tested=$(grep -c '^unproven' "$OUT/prove.log" || true)
  echo "   $f: $laws laws proven$([[ $tested != 0 ]] && echo ", $tested tested")"
done
# the obligations of the API, exactly: a dropped `@noabort` or a weakened one fails
grep '^noabort' "$OUT/prove.log" | sed -E 's/ +/ /g' | diff -u tests/noabort.expect - || fail "the @noabort obligations differ from tests/noabort.expect"
$C c src/zstd.clvr --require-noabort -o "$OUT/zstd.c" > "$OUT/noabort.log" 2>&1 || { cat "$OUT/noabort.log"; fail "--require-noabort"; }
sites=$(python3 tools/sites.py src/zstd.clvr 2>&1 | grep -v '^?:0:0  out' | grep -c '^src/' || true)
[[ $sites == 0 ]] || { python3 tools/sites.py src/zstd.clvr; fail "trap sites left in the decoder"; }
# the same on the wasm target: its optimizer differs, and a site kept there traps in
# dist/clever_zstd.wasm (two such loads went unchecked before round 5)
wsites=$(python3 tools/sites.py src/zstd.clvr --target wasm 2>&1 | grep -v '^?:0:0  out' | grep -c '^src/' || true)
[[ $wsites == 0 ]] || { python3 tools/sites.py src/zstd.clvr --target wasm; fail "trap sites left on the wasm target"; }
echo "   every decoder export @noabort (the workspace entry strict); no trap site left"

step "predefined FSE tables"
python3 -I tests/check_tables.py
python3 -I tests/check_codes.py

$C header src/zstd.clvr -o "$OUT/zstd_clever.h"
if [[ $have_zstd == 0 ]]; then
  echo "== skipped: the C, fuzz and wasm sections need libzstd and the zstd CLI"; exit 0
fi

step "corpus"
# one directory per tier, so a quick run never sees the full run's frames
CORPUS="$OUT/corpus-quick"; [[ $full == 1 ]] && CORPUS="$OUT/corpus-full"
if [[ $full == 1 ]]; then python3 -I tests/corpus.py "$CORPUS"; else python3 -I tests/corpus.py "$CORPUS" --quick; fi
# every feature the decoder must handle occurs in the frames (an independent header walker)
python3 -I tests/walk.py "$CORPUS"/zst/*.zst | tail -1
CC_ZSTD=(-I "$OUT" -I "$ZSTD_INC" -L "$ZSTD_LIB" -lzstd)

step "C: exact decoding, -O2 and ASan/UBSan"
clang -O2 -w tests/c/dcheck.c "$OUT/zstd.c" "${CC_ZSTD[@]}" -o "$OUT/dcheck"
"$OUT/dcheck" -q -e "$CORPUS/expect" "$CORPUS"/zst/*.zst | tail -1
clang -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=undefined tests/c/dcheck.c "$OUT/zstd.c" "${CC_ZSTD[@]}" -o "$OUT/dcheck_asan"
"$OUT/dcheck_asan" -q -e "$CORPUS/expect" "$CORPUS"/zst/*.zst | tail -1
clang -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=all tests/c/edges.c "$OUT/zstd.c" "${CC_ZSTD[@]}" -o "$OUT/edges_asan"
"$OUT/edges_asan" | tail -1

step "dictionaries and streaming (ASan/UBSan)"
clang -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=all tests/c/stream.c "$OUT/zstd.c" "${CC_ZSTD[@]}" -o "$OUT/stream_asan"
"$OUT/stream_asan"

step "RFC conformance regressions (ASan/UBSan)"
clang -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=all -I "$OUT" tests/c/conformance.c "$OUT/zstd.c" -o "$OUT/conformance_asan"
"$OUT/conformance_asan"

step "differential fuzzing against libzstd (ASan/UBSan)"
clang -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=undefined tests/c/dfuzz.c "$OUT/zstd.c" "${CC_ZSTD[@]}" -o "$OUT/dfuzz"
iters=20000; [[ $full == 1 ]] && iters=400000
fdir="$OUT/fuzz-$(date +%s)"; mkdir -p "$fdir"
ls "$CORPUS"/zst/*.zst | awk 'NR % 3 == 0' > "$OUT/fuzz-seeds.txt"
tools/heavy.sh "$OUT/dfuzz" 1 "$iters" "$fdir" $(cat "$OUT/fuzz-seeds.txt") | tail -1
# every input only Clever rejects must fail one of the RFC rules Clever enforces exactly
python3 -I tests/triage.py "$fdir"

step "encoder: round trips through four decoders, zstd -t, ASan/UBSan"
clang -O2 -w tests/c/ccheck.c "$OUT/zstd.c" "${CC_ZSTD[@]}" -o "$OUT/ccheck"
clang -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=undefined tests/c/ccheck.c "$OUT/zstd.c" "${CC_ZSTD[@]}" -o "$OUT/ccheck_asan"
levels=1,2,3,5,7,9,12,16,19; [[ $full == 1 ]] && levels=1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19
"$OUT/ccheck" "$levels" "$CORPUS"/raw/* | tail -1
edir="$OUT/enc-$(date +%s)"; mkdir -p "$edir"
"$OUT/ccheck_asan" -o "$edir" 1,3,9,19 "$CORPUS"/raw/* | tail -1
${ZSTD:-/opt/homebrew/bin/zstd} -t -q "$edir"/*.zst && echo "zstd -t: $(ls "$edir" | wc -l | tr -d ' ') frames"
python3 -I tests/window.py "$CORPUS/raw"
if [[ $full == 1 ]]; then
  # the two-symbol path on every 4-stream section: the same outputs and verdicts
  X2="out/x2-forced-$(date +%s)"; mkdir -p "$X2"; cp -R src clever.toml "$X2/"
  sed -i '' -e 's/^const X2_MIN: U64 = [0-9]*u64/const X2_MIN: U64 = 0u64/' -e 's/^const X2_BITS: U64 = [0-9]*u64/const X2_BITS: U64 = 64u64/' "$X2/src/workspace.clvr"
  grep -q '^const X2_MIN: U64 = 0u64' "$X2/src/workspace.clvr" || fail "cannot force the two-symbol path"
  $C c "$X2/src/zstd.clvr" -o "$X2/zstd.c" > /dev/null
  $C header "$X2/src/zstd.clvr" -o "$X2/zstd_clever.h"
  clang -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=undefined -I "$X2" tests/c/dcheck.c "$X2/zstd.c" "${CC_ZSTD[@]}" -o "$X2/dcheck"
  clang -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=undefined -I "$X2" tests/c/dfuzz.c "$X2/zstd.c" "${CC_ZSTD[@]}" -o "$X2/dfuzz"
  "$X2/dcheck" -q -e "$CORPUS/expect" "$CORPUS"/zst/*.zst | tail -1
  mkdir -p "$X2/f1" "$X2/f2"
  a=$(tools/heavy.sh "$OUT/dfuzz" 1 40000 "$X2/f1" $(cat "$OUT/fuzz-seeds.txt") | tail -1)
  b=$(tools/heavy.sh "$X2/dfuzz" 1 40000 "$X2/f2" $(cat "$OUT/fuzz-seeds.txt") | tail -1)
  [[ "$a" == "$b" && "$(ls "$X2/f1")" == "$(ls "$X2/f2")" ]] || fail "the two-symbol path changes a verdict: $a / $b"
  echo "two-symbol path forced: $b"
fi

step "wasm: LLVM route and clever wasm --direct"
$C wasm src/zstd.clvr --require-noabort -o "$OUT/zstd.llvm.wasm"
$C wasm src/zstd.clvr --direct --require-noabort -o "$OUT/zstd.direct.wasm"
command -v wasm-validate > /dev/null && wasm-validate "$OUT/zstd.direct.wasm"
node --no-maglev tests/wasm/dcheck.mjs "$CORPUS/expect" "$OUT/zstd.llvm.wasm,$OUT/zstd.direct.wasm" "$CORPUS"/zst/*.zst
# the encoder on wasm: the same bytes as native C (the frames of the encoder section)
node --no-maglev tests/wasm/ccheck.mjs "$CORPUS/raw" "$edir" 1,3,9,19 "$OUT/zstd.llvm.wasm,$OUT/zstd.direct.wasm"

node --no-maglev tests/wasm/stream.mjs "$OUT/zstd.llvm.wasm" "$OUT/zstd.direct.wasm"

# Use the identical vectors and assertions against both Wasm implementations.
clang -target wasm32 -O1 -ffreestanding -nostdlib -I "$OUT" -c tests/c/conformance.c -o "$OUT/conformance.o"
wasm-ld --no-entry --import-memory --allow-undefined --global-base=4194304 --export=conformance "$OUT/conformance.o" -o "$OUT/conformance.wasm"
node --no-maglev tests/wasm/conformance.mjs "$OUT/conformance.wasm" "$OUT/zstd.llvm.wasm" "$OUT/zstd.direct.wasm"

step "dist/ and clever.lock are current"
tools/dist.sh "$OUT/dist" > /dev/null
for f in clever_zstd.c clever_zstd.h clever_zstd.wasm; do
  cmp -s "$OUT/dist/$f" "dist/$f" || fail "dist/$f differs from what the sources and this compiler give: run tools/dist.sh"
done
# a rebuilt compiler changes only the toolchain line: a note, not a failure (the zstd
# package's surface itself must match)
if ! $C lock tests/unit > "$OUT/lock.log" 2>&1; then
  grep -qv '^toolchain:' "$OUT/lock.log" && { cat "$OUT/lock.log"; fail "clever.lock differs from the zstd package: review, then clever lock tests/unit --accept"; }
  echo "   note: the compiler differs from the one clever.lock was accepted with ($(cut -c1-80 "$OUT/lock.log")...)"
fi
echo "   dist/ regenerates byte for byte; tests/unit/clever.lock's zstd surface matches"
echo "== all passed"
