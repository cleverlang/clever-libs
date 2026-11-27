#!/usr/bin/env bash
# The gate: everything that must hold before a commit (README.md, "Tests").
#
#   tests/run.sh            the fast tier: a few minutes once proofs are cached
#   tests/run.sh --full     larger inputs and the long fuzzing campaign (260,000 runs)
#
#  1. obligations: `clever check`; `clever prove` of every module (each law proven, or
#     listed in tests/tested_laws.txt and passing `clever test`); every export
#     `@noabort(strict)`, exactly the lines of tests/noabort.expect;
#     `clever c --require-noabort`; no trap site left (tools/sites.py)
#  2. checksums against zlib's crc32 and adler32
#  3. inflate: zlib's streams (levels 0..9, five strategies, raw and zlib, memLevel 1)
#     decoded exactly and rejected one byte short
#  4. deflate: every level, raw and zlib, decoded by zlib and by Clever, within the bound,
#     rejected one byte short, independent of the workspace's contents
#  5. PNG decoding: the corpus (tests/corpus.py, every color type x depth x filter x
#     interlace, IDAT splits, tRNS/PLTE, window sizes) and the benchmark images, byte for
#     byte libpng's in RAW and RGBA8, at -O2 and under ASan/UBSan; exact destination and
#     workspace sizes, one byte less failing
#  6. PNG encoding: every image re-encoded at levels 0, 1, 6, 9 decodes to the same pixels
#     through libpng and Clever
#  7. differential fuzzing under ASan/UBSan: mutated PNGs against libpng (every
#     Clever-only rejection one of the strict rules of docs/DESIGN.md), mutated zlib and raw
#     DEFLATE streams against zlib, random images through the encoder
#  8. wasm: `clever wasm` (LLVM) and `clever wasm --direct` decode the corpus as libpng
#     does and encode byte for byte as native C
#  9. dist/ regenerates byte for byte, and tests/unit/clever.lock (the trust surface of
#     the png package) is current
#
# Needs clang, node, python3, Homebrew libpng (its zlib is the system's). Heavy steps take
# the host lock (tools/heavy.sh). CLEVER_TV=strict: a function the translation validator
# rejects is an error. Expected outputs never come from the code under test: they are
# libpng's, zlib's, and the inputs themselves.
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
C=tools/clever.sh
OUT=out/test
mkdir -p "$OUT"
full=0; [[ ${1:-} == --full ]] && full=1
fail() { echo "FAIL: $*"; exit 1; }
step() { echo "== $*"; }
PNGI=${PNG_INC:-/opt/homebrew/opt/libpng/include}
PNGL=${PNG_LIB:-/opt/homebrew/opt/libpng/lib}
[[ -f $PNGI/png.h ]] || fail "libpng not found (set PNG_INC and PNG_LIB)"
CC_PNG=(-I "$OUT" -I "$PNGI" -L "$PNGL" -lpng16 -lz)
ASAN=(-O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=all)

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
$C c src/api.clvr --require-noabort -o "$OUT/png.c" > "$OUT/noabort.log" 2>&1 || { cat "$OUT/noabort.log"; fail "--require-noabort"; }
$C header src/api.clvr -o "$OUT/png_clever.h"
sites=$(python3 tools/sites.py src/api.clvr 2>&1 | grep -c '^src/' || true)
[[ $sites == 0 ]] || { python3 tools/sites.py src/api.clvr; fail "C trap sites left"; }
wsites=$(python3 tools/sites.py src/api.clvr --target wasm 2>&1 | grep -c '^src/' || true)
[[ $wsites == 0 ]] || { python3 tools/sites.py src/api.clvr --target wasm; fail "wasm trap sites left"; }
echo "   $(wc -l < tests/noabort.expect | tr -d ' ') exports @noabort(strict), proven; no C or wasm trap site left"

step "checksums, inflate, deflate (native and ASan/UBSan)"
clang -O2 -w -I "$OUT" tests/c/checksums.c "$OUT/png.c" -lz -o "$OUT/checksums" && "$OUT/checksums"
clang -O2 -w -I "$OUT" tests/c/inflate_rt.c "$OUT/png.c" -lz -o "$OUT/inflate_rt"
clang -O2 -w -I "$OUT" tests/c/deflate_rt.c "$OUT/png.c" -lz -o "$OUT/deflate_rt"
if [[ $full == 1 ]]; then tools/heavy.sh "$OUT/inflate_rt" | tail -1; else tools/heavy.sh "$OUT/inflate_rt" --quick | tail -1; fi
tools/heavy.sh "$OUT/deflate_rt" | tail -1
clang "${ASAN[@]}" -I "$OUT" tests/c/checksums.c "$OUT/png.c" -lz -o "$OUT/checksums_asan" && "$OUT/checksums_asan" | tail -1

step "PNG decoding against libpng"
CORPUS="$OUT/corpus-quick"; [[ $full == 1 ]] && CORPUS="$OUT/corpus-full"
if [[ $full == 1 ]]; then python3 -I tests/corpus.py "$CORPUS"; else python3 -I tests/corpus.py "$CORPUS" --quick; fi
mkdir -p "$OUT/bench"
clang -O2 -w -I "$PNGI" bench/corpus.c -L "$PNGL" -lpng16 -lz -lm -o "$OUT/corpus_gen" && "$OUT/corpus_gen" "$OUT/bench" > /dev/null
IMAGES=("$CORPUS"/png/*.png "$OUT"/bench/*.png)
clang -O2 -w tests/c/pngcheck.c "$OUT/png.c" "${CC_PNG[@]}" -o "$OUT/pngcheck"
"$OUT/pngcheck" -q "${IMAGES[@]}" | tail -1
clang "${ASAN[@]}" tests/c/pngcheck.c "$OUT/png.c" "${CC_PNG[@]}" -o "$OUT/pngcheck_asan"
"$OUT/pngcheck_asan" -q "${IMAGES[@]}" | tail -1

step "PNG encoding"
clang -O2 -w tests/c/enccheck.c "$OUT/png.c" "${CC_PNG[@]}" -o "$OUT/enccheck"
rm -rf "$OUT/wnat" && mkdir -p "$OUT/wnat"
"$OUT/enccheck" -w "$OUT/wnat" "${IMAGES[@]}" | tail -2

step "differential fuzzing (ASan/UBSan)"
clang "${ASAN[@]}" tests/c/dfuzz.c "$OUT/png.c" "${CC_PNG[@]}" -o "$OUT/dfuzz"
ls "$CORPUS"/png/*.png | awk 'NR % 4 == 0' > "$OUT/fuzz-seeds.txt"
ls "$OUT"/bench/icon*.png "$OUT"/bench/sprite*.png >> "$OUT/fuzz-seeds.txt"
fdir="$OUT/fuzz-$(date +%s)"; mkdir -p "$fdir"
np=20000; nz=20000; ne=2000
[[ $full == 1 ]] && { np=150000; nz=100000; ne=10000; }
seed=$(date +%s)
tools/heavy.sh "$OUT/dfuzz" png "$seed" "$np" "$fdir" $(cat "$OUT/fuzz-seeds.txt") | tail -1
tools/heavy.sh "$OUT/dfuzz" zlib "$seed" "$nz" "$fdir" $(cat "$OUT/fuzz-seeds.txt") | tail -1
"$OUT/dfuzz" enc "$seed" "$ne" "$fdir" | tail -1

step "wasm: the LLVM route and clever wasm --direct"
$C wasm src/api.clvr --require-noabort -o "$OUT/png.llvm.wasm"
$C wasm src/api.clvr --direct --require-noabort -o "$OUT/png.direct.wasm"
command -v wasm-validate > /dev/null && wasm-validate "$OUT/png.direct.wasm" && wasm-validate "$OUT/png.llvm.wasm"
command -v wasm2wat > /dev/null && python3 -I tools/wasm_traps.py "$OUT/png.direct.wasm" > /dev/null || { python3 -I tools/wasm_traps.py "$OUT/png.direct.wasm"; fail "reachable trap check in direct wasm"; }
command -v wasm2wat > /dev/null && python3 -I tools/wasm_traps.py "$OUT/png.llvm.wasm" > /dev/null || { python3 -I tools/wasm_traps.py "$OUT/png.llvm.wasm"; fail "reachable trap check in llvm wasm"; }
sed 's/^int main(/static int pngcheck_main(/' tests/c/pngcheck.c > "$OUT/pngcheck_lib.c"
clang -O2 -w tests/c/expect.c "$OUT/pngcheck_lib.c" "$OUT/png.c" "${CC_PNG[@]}" -o "$OUT/expect"
rm -rf "$OUT/wexp" && mkdir -p "$OUT/wexp"
"$OUT/expect" "$OUT/wexp" "${IMAGES[@]}"
# --no-maglev: node 24.14.1 can hang at exit after printing both verdicts, its main thread in
# Environment::Exit waiting on a worker stuck in MaglevCompiler::Compile (a macOS sample)
node --no-maglev tests/wasm/check.mjs "$OUT/wexp" "$OUT/wnat" "$OUT/png.llvm.wasm,$OUT/png.direct.wasm" "${IMAGES[@]}"

step "dist/ and clever.lock are current"
tools/dist.sh "$OUT/dist" > /dev/null
for f in clever_png.c clever_png.h clever_png.wasm; do
  cmp -s "$OUT/dist/$f" "dist/$f" || fail "dist/$f differs from what the sources and this compiler give: run tools/dist.sh"
done
if ! $C lock tests/unit > "$OUT/lock.log" 2>&1; then
  grep -qv '^toolchain:' "$OUT/lock.log" && { cat "$OUT/lock.log"; fail "clever.lock differs from the png package: review, then clever lock tests/unit --accept"; }
  echo "   note: the compiler differs from the one clever.lock was accepted with"
fi
echo "   dist/ regenerates byte for byte; tests/unit/clever.lock's png surface matches"
echo "== all passed"
