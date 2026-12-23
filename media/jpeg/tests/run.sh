#!/usr/bin/env bash
# The gate: everything that must hold before a commit (README.md, "Tests").
#
#   tests/run.sh            the fast tier: a few minutes once proofs are cached
#   tests/run.sh --full     the full corpus, every encoder setting, the long fuzzing campaign
#
#  1. obligations: `clever check`; `clever prove` of every module (each law proven, or
#     listed in tests/tested_laws.txt and passing `clever test`); every export
#     `@noabort(strict)`, exactly the lines of tests/noabort.expect;
#     `clever c --require-noabort` and `clever wasm --require-noabort` (both routes); no
#     trap site left on the C target or the wasm target (tools/sites.py --target c|wasm)
#  2. decoding: the generated corpus (tests/corpus.py: every sampling layout, quality,
#     progressive scripts, restart intervals, gray, RGB, non-interleaved scans) and the
#     benchmark images, byte for byte libjpeg-turbo's in RGB, RGBA and GRAY, at -O2 and
#     under ASan/UBSan; exact destination and workspace sizes, one byte less failing
#  3. encoding: generated images in every format, subsampling and a spread of qualities and
#     restart intervals, byte for byte the file libjpeg-turbo writes
#  4. differential fuzzing under ASan/UBSan: mutated JPEGs against libjpeg-turbo (identical
#     pixels whenever both decode; no stream decoded that libjpeg-turbo rejects), random
#     images through both encoders; with cargo, verdicts against zune-jpeg and jpeg-decoder
#  5. wasm: `clever wasm` (LLVM) and `clever wasm --direct` decode the corpus as
#     libjpeg-turbo does and encode byte for byte as it does
#  6. dist/ regenerates byte for byte
#
# Needs clang, node, python3, Homebrew libjpeg-turbo (cjpeg for the corpus). Heavy steps
# take the host lock (tools/heavy.sh). CLEVER_TV=strict: a function the translation
# validator rejects is an error. Expected outputs never come from the code under test: they
# are libjpeg-turbo's.
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
C=tools/clever.sh
OUT=out/test
mkdir -p "$OUT"
full=0; [[ ${1:-} == --full ]] && full=1
fail() { echo "FAIL: $*"; exit 1; }
step() { echo "== $*"; }
J=${JPEG_TURBO:-/opt/homebrew/opt/jpeg-turbo}
[[ -f $J/include/jpeglib.h ]] || fail "libjpeg-turbo not found (set JPEG_TURBO)"
CC_J=(-I "$OUT" -I "$J/include" -L "$J/lib" -ljpeg -lm)
ASAN=(-O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=all)

step "obligations"
$C check src/api.clvr > /dev/null
total=0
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
  total=$((total + laws))
  [[ $f == src/api.clvr ]] && grep '^noabort' "$OUT/prove.log" | sed -E 's/ +/ /g' > "$OUT/noabort.txt"
  echo "   $f: $laws laws proven$([[ $tested != 0 ]] && echo ", $tested tested")"
done
diff -u tests/noabort.expect "$OUT/noabort.txt" || fail "the @noabort obligations differ from tests/noabort.expect"
$C c src/api.clvr --require-noabort -o "$OUT/jpeg.c" > "$OUT/noabort.log" 2>&1 || { cat "$OUT/noabort.log"; fail "--require-noabort"; }
$C header src/api.clvr -o "$OUT/clever_jpeg.h"
for target in c wasm; do
  sites=$(python3 tools/sites.py src/api.clvr --target $target 2>&1 | grep -c '^src/' || true)
  [[ $sites == 0 ]] || { python3 tools/sites.py src/api.clvr --target $target; fail "trap sites left (target $target)"; }
done
grep -n 'unsafe' src/*.clvr && fail "unsafe in src/"
echo "   $total laws proven; $(wc -l < tests/noabort.expect | tr -d ' ') exports @noabort(strict), proven; no trap site left on the C or the wasm target; no unsafe"

step "decoding against libjpeg-turbo"
CORPUS="$OUT/corpus-quick"; [[ $full == 1 ]] && CORPUS="$OUT/corpus-full"
if [[ $full == 1 ]]; then python3 -I tests/corpus.py "$CORPUS" | tail -1; else python3 -I tests/corpus.py "$CORPUS" --quick | tail -1; fi
mkdir -p "$OUT/bench"
clang -O2 -w -I "$J/include" bench/corpus.c -L "$J/lib" -ljpeg -lm -o "$OUT/corpus_gen" && "$OUT/corpus_gen" "$OUT/bench" > /dev/null
find "$CORPUS/jpg" -name '*.jpg' | sort > "$OUT/images.txt"
ls "$OUT"/bench/*.jpg >> "$OUT/images.txt"
clang -O2 -w tests/c/jcheck.c "$OUT/jpeg.c" "${CC_J[@]}" -o "$OUT/jcheck"
tr '\n' '\0' < "$OUT/images.txt" | xargs -0 -n 3000 "$OUT/jcheck" -q | grep -E '^(FAIL|jcheck)' | tee "$OUT/jcheck.log" | tail -3
grep -q '^FAIL' "$OUT/jcheck.log" && fail "decoding differs from libjpeg-turbo"
grep '^jcheck' "$OUT/jcheck.log" | grep -qv ' 0 FAILED' && fail "decoding differs from libjpeg-turbo"
clang "${ASAN[@]}" tests/c/jcheck.c "$OUT/jpeg.c" "${CC_J[@]}" -o "$OUT/jcheck_asan"
tr '\n' '\0' < "$OUT/images.txt" | xargs -0 -n 3000 "$OUT/jcheck_asan" -q | grep -E '^(FAIL|jcheck)' > "$OUT/jcheck_asan.log" || true
grep '^jcheck' "$OUT/jcheck_asan.log" | grep -qv ' 0 FAILED' && { cat "$OUT/jcheck_asan.log"; fail "decoding under ASan/UBSan"; }
echo "   the same under ASan/UBSan"

step "encoding against libjpeg-turbo"
clang -O2 tests/c/quantcheck.c -o "$OUT/quantcheck" && "$OUT/quantcheck" || fail "quantizer reciprocals"
clang -O2 -w tests/c/enccheck.c "$OUT/jpeg.c" "${CC_J[@]}" -o "$OUT/enccheck"
if [[ $full == 1 ]]; then tools/heavy.sh "$OUT/enccheck" --full | tail -1; else "$OUT/enccheck" | tail -1; fi
clang "${ASAN[@]}" tests/c/enccheck.c "$OUT/jpeg.c" "${CC_J[@]}" -o "$OUT/enccheck_asan"
"$OUT/enccheck_asan" 7 | tail -1

step "differential fuzzing (ASan/UBSan)"
clang "${ASAN[@]}" tests/c/dfuzz.c "$OUT/jpeg.c" "${CC_J[@]}" -o "$OUT/dfuzz"
awk 'NR % 5 == 0' "$OUT/images.txt" | grep -v '/bench/' > "$OUT/fuzz-seeds.txt"
ls "$OUT"/bench/thumb*.jpg >> "$OUT/fuzz-seeds.txt"
fdir="$OUT/fuzz-$(date +%s)"; mkdir -p "$fdir"
nd=30000; ne=3000; nz=3000
[[ $full == 1 ]] && { nd=400000; ne=40000; nz=40000; }
seed=$(date +%s)
tools/heavy.sh "$OUT/dfuzz" dec "$seed" "$nd" "$fdir" $(cat "$OUT/fuzz-seeds.txt") | tail -3
tools/heavy.sh "$OUT/dfuzz" enc "$seed" "$ne" "$fdir" | tail -1
if command -v cargo > /dev/null 2>&1 && (cd bench/rust && RUSTFLAGS="-C target-cpu=native" cargo build --release -q 2> /dev/null); then
  clang -O1 -g -w -DWITH_RUST tests/c/dfuzz.c "$OUT/jpeg.c" bench/rust/target/release/librustjpeg_bench.a "${CC_J[@]}" -o "$OUT/dfuzz_rust"
  tools/heavy.sh "$OUT/dfuzz_rust" zune "$seed" "$nz" "$fdir" $(cat "$OUT/fuzz-seeds.txt") | tail -2
else
  echo "   (cargo or the Rust crates are not available: the zune-jpeg / jpeg-decoder verdicts were skipped)"
fi
rmdir "$fdir" 2> /dev/null || fail "fuzzing left failing inputs in $fdir"

step "wasm: the LLVM route and clever wasm --direct"
$C wasm src/api.clvr --require-noabort -o "$OUT/jpeg.llvm.wasm" > "$OUT/wasm.log" 2>&1 || { cat "$OUT/wasm.log"; fail "clever wasm --require-noabort"; }
$C wasm src/api.clvr --direct --require-noabort -o "$OUT/jpeg.direct.wasm" > "$OUT/wasm.log" 2>&1 || { cat "$OUT/wasm.log"; fail "clever wasm --direct --require-noabort"; }
command -v wasm-validate > /dev/null && wasm-validate "$OUT/jpeg.direct.wasm" && wasm-validate "$OUT/jpeg.llvm.wasm"
clang -O2 -w tests/c/expect.c "$OUT/jpeg.c" "${CC_J[@]}" -o "$OUT/expect"
rm -rf "$OUT/wexp" && mkdir -p "$OUT/wexp"
grep -v '/bench/photo-4k\|/bench/gray' "$OUT/images.txt" > "$OUT/wasm-images.txt"
tr '\n' '\0' < "$OUT/wasm-images.txt" | xargs -0 -n 3000 "$OUT/expect" "$OUT/wexp" | tail -1
# --no-maglev: node 24 can hang at exit in MaglevCompiler (seen in clever-png)
tr '\n' '\0' < "$OUT/wasm-images.txt" | xargs -0 -n 3000 node --no-maglev tests/wasm/check.mjs "$OUT/wexp" "$OUT/jpeg.llvm.wasm,$OUT/jpeg.direct.wasm"

step "dist/ is current"
tools/dist.sh "$OUT/dist" > /dev/null
for f in clever_jpeg.c clever_jpeg.h clever_jpeg.wasm clever_jpeg.direct.wasm; do
  cmp -s "$OUT/dist/$f" "dist/$f" || fail "dist/$f differs from what the sources and this compiler give: run tools/dist.sh"
done
echo "   dist/ regenerates byte for byte"
echo "== all passed"
