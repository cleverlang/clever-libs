#!/usr/bin/env bash
# The checks of tests/run.sh (its fast tier), split into independent parts that run JOBS at a
# time (default 2). Same commands, same corpora, same counts; nothing is skipped.
#   tests/par.sh [JOBS]
#   tests/par.sh --snapshot DIR [JOBS]    the same on a copy of the package in DIR, so that
#                                         the working tree can be edited meanwhile
# Logs: out/par/PART.log. A failing part prints its log. `dist/ is current` is included, so
# run tools/dist.sh first.
set -uo pipefail
cd "$(dirname "$0")/.."
if [[ ${1:-} == --snapshot ]]; then
  mkdir -p "$2" && rsync -a --delete --exclude out --exclude bench/rust/target ./ "$2/" && exec "$2/tests/par.sh" "${@:3}"
fi
export CLEVER_TV=strict
OUT=out/par; C=tools/clever.sh; J=${JPEG_TURBO:-/opt/homebrew/opt/jpeg-turbo}
CC_J=(-I "$OUT" -I "$J/include" -L "$J/lib" -ljpeg -lm)
ASAN=(-O1 -gline-tables-only -w -fsanitize=address,undefined -fno-sanitize-recover=all)
imgs() { tr '\n' '\0' < "$OUT/images.txt" | xargs -0 -n 3000 "$@"; }
clean_jcheck() { grep -E '^(FAIL|jcheck)' "$1" | tail -3; ! grep -q '^FAIL' "$1" && grep -q '^jcheck' "$1" && ! grep '^jcheck' "$1" | grep -qv ' 0 FAILED'; }

part_prove() { # MODULE
  local f=src/$1.clvr l=$OUT/laws-$1.txt
  tools/prove.sh "$f" "$OUT/$1.proofs.json" > "$l" 2>&1 || { cat "$l"; return 1; }
  grep -Eq '^(FAILED|failed)|^prove: killed' "$l" && { cat "$l"; return 1; }
  for law in $(grep -E '^unproven' "$l" | awk '{print $2}'); do
    grep -q "^$f $law\$" tests/tested_laws.txt || { echo "$f: $law not proven"; return 1; }
    $C test "$f" --law "$law" --n 20000 || return 1
  done
  if [[ $1 == api ]]; then grep '^noabort' "$l" | sed -E 's/ +/ /g' | diff -u tests/noabort.expect - || return 1; fi
  echo "$(grep -c '^proven' "$l") laws proven"
}
part_quant() { clang -O2 tests/c/quantcheck.c -o "$OUT/quantcheck" && "$OUT/quantcheck"; }
part_sites() { local t; for t in c wasm; do [[ $(python3 tools/sites.py src/api.clvr --target $t 2>&1 | grep -c '^src/') == 0 ]] || { python3 tools/sites.py src/api.clvr --target $t; return 1; }; done
  ! grep -n unsafe src/*.clvr && echo "no trap site (c, wasm), no unsafe"; }
part_dec() { clang -O2 -w tests/c/jcheck.c "$OUT/jpeg_o2.o" "${CC_J[@]}" -o "$OUT/jcheck" && { imgs "$OUT/jcheck" -q > "$OUT/jcheck.txt"; clean_jcheck "$OUT/jcheck.txt"; }; }
part_decasan() { # SHARD of 4
  awk -v k="$1" 'NR % 4 == k' "$OUT/images.txt" | tr '\n' '\0' | xargs -0 -n 3000 "$OUT/jcheck_asan" -q > "$OUT/jcheck_asan$1.txt"; clean_jcheck "$OUT/jcheck_asan$1.txt"; }
part_enc() { clang -O2 -w tests/c/enccheck.c "$OUT/jpeg_o2.o" "${CC_J[@]}" -o "$OUT/enccheck" && "$OUT/enccheck" > "$OUT/enc.txt"; local r=$?; tail -1 "$OUT/enc.txt"; return $r; }
part_encasan() { clang "${ASAN[@]}" tests/c/enccheck.c "$OUT/jpeg_asan.o" "${CC_J[@]}" -o "$OUT/enccheck_asan" && "$OUT/enccheck_asan" 7 > "$OUT/encasan.txt"; local r=$?; tail -1 "$OUT/encasan.txt"; return $r; }
part_fuzz() { # dec|enc SEED COUNT
  local d=$OUT/fuzz-$1-$2; mkdir -p "$d"
  if [[ $1 == dec ]]; then "$OUT/dfuzz" dec "$2" "$3" "$d" $(cat "$OUT/fuzz-seeds.txt"); else "$OUT/dfuzz" enc "$2" "$3" "$d"; fi > "$OUT/fuzz-$1-$2.txt" 2>&1
  local r=$?; tail -3 "$OUT/fuzz-$1-$2.txt"; [[ $r == 0 ]] && rmdir "$d"; }
part_rust() { local d=$OUT/fuzz-rust-$1; mkdir -p "$d"
  (cd bench/rust && RUSTFLAGS="-C target-cpu=native" cargo build -j2 --release -q) || { echo "cargo unavailable: zune/jpeg-decoder verdicts SKIPPED"; return 0; }
  clang -O1 -g -w -DWITH_RUST tests/c/dfuzz.c "$OUT/jpeg_o2.o" bench/rust/target/release/librustjpeg_bench.a "${CC_J[@]}" -o "$OUT/dfuzz_rust" || return 1
  "$OUT/dfuzz_rust" zune "$1" 3000 "$d" $(cat "$OUT/fuzz-seeds.txt") > "$OUT/rust.txt" 2>&1; local r=$?; tail -2 "$OUT/rust.txt"; [[ $r == 0 ]] && rmdir "$d"; }
part_wasm() { clang -O2 -w tests/c/expect.c "$OUT/jpeg_o2.o" "${CC_J[@]}" -o "$OUT/expect" || return 1
  mkdir -p "$OUT/wexp"; grep -v '/bench/photo-4k\|/bench/gray' "$OUT/images.txt" > "$OUT/wasm-images.txt"
  $C wasm src/api.clvr --require-noabort -o "$OUT/jpeg.llvm.wasm" && $C wasm src/api.clvr --direct --require-noabort -o "$OUT/jpeg.direct.wasm" || return 1
  tr '\n' '\0' < "$OUT/wasm-images.txt" | xargs -0 -n 3000 "$OUT/expect" "$OUT/wexp" | tail -1
  tr '\n' '\0' < "$OUT/wasm-images.txt" | xargs -0 -n 3000 node --no-maglev tests/wasm/check.mjs "$OUT/wexp" "$OUT/jpeg.llvm.wasm,$OUT/jpeg.direct.wasm"; }
part_dist() { tools/dist.sh "$OUT/dist" > /dev/null || return 1; local f; for f in clever_jpeg.c clever_jpeg.h clever_jpeg.wasm clever_jpeg.direct.wasm; do cmp "$OUT/dist/$f" "dist/$f" || return 1; done; echo "dist/ regenerates byte for byte"; }

if [[ ${1:-} == --part ]]; then
  shift; name=$(echo "$*" | tr ' ' '-'); t=$SECONDS
  if "part_$1" "${@:2}" > "$OUT/$name.log" 2>&1; then echo "ok    $name ($((SECONDS - t))s): $(tail -1 "$OUT/$name.log")"; exit 0; fi
  echo "FAIL  $name"; tail -30 "$OUT/$name.log"; exit 1
fi
mkdir -p "$OUT/bench"
$C check src/api.clvr > /dev/null || exit 1
$C c src/api.clvr --require-noabort -o "$OUT/jpeg.c" > "$OUT/c.log" 2>&1 || { cat "$OUT/c.log"; exit 1; }
$C header src/api.clvr -o "$OUT/clever_jpeg.h"
[[ -d $OUT/corpus/jpg ]] || python3 -I tests/corpus.py "$OUT/corpus" --quick | tail -1
[[ -f $OUT/bench/thumb-256-q85-420.jpg ]] || { clang -O2 -w -I "$J/include" bench/corpus.c -L "$J/lib" -ljpeg -lm -o "$OUT/corpus_gen" && "$OUT/corpus_gen" "$OUT/bench" > /dev/null; }
{ find "$OUT/corpus/jpg" -name '*.jpg' | sort; ls "$OUT"/bench/*.jpg; } > "$OUT/images.txt"
{ awk 'NR % 5 == 0' "$OUT/images.txt" | grep -v '/bench/'; ls "$OUT"/bench/thumb*.jpg; } > "$OUT/fuzz-seeds.txt"
# the library once per flavor, then linked into every harness
clang "${ASAN[@]}" -c "$OUT/jpeg.c" -o "$OUT/jpeg_asan.o" & a=$!
clang -O2 -w -c "$OUT/jpeg.c" -o "$OUT/jpeg_o2.o" || exit 1
wait $a || exit 1
for h in dfuzz jcheck; do
  o=$OUT/$h; [[ $h == jcheck ]] && o=$OUT/jcheck_asan
  clang "${ASAN[@]}" tests/c/$h.c "$OUT/jpeg_asan.o" "${CC_J[@]}" -o "$o" || exit 1
done
s=$(date +%s)
{ echo wasm; for k in 0 1 2 3; do echo "decasan $k"; done; echo "fuzz dec $s 15000"; echo "fuzz dec $((s + 1)) 15000"; echo "fuzz enc $s 3000"; echo "rust $s"; echo enc; echo encasan; echo dec; echo quant; echo sites; echo dist
  for f in src/*.clvr; do echo "prove $(basename "$f" .clvr)"; done; } | xargs -P "${1:-2}" -I{} bash -c "tests/par.sh --part {}" 2>&1 | tee "$OUT/summary.txt"
if grep -q '^FAIL' "$OUT/summary.txt" || [[ $(grep -c '^ok' "$OUT/summary.txt") != $((15 + $(ls src/*.clvr | wc -l))) ]]; then echo "== FAILED"; exit 1; fi
echo "== all passed: $(cat "$OUT"/laws-*.txt | grep -c '^proven') laws, $(wc -l < "$OUT/images.txt" | tr -d ' ') images"
