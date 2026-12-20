#!/usr/bin/env bash
# The gate: everything that must hold before a commit (README.md, "Tests").
#
#   tests/run.sh            the fast tier
#   tests/run.sh --full     larger inputs, every inflate stream size, longer fuzzing
#
#  1. obligations: `clever check`; `clever prove` of every module (each law proven, or
#     listed in tests/tested_laws.txt and passing `clever test --n 20000`); every export
#     `@noabort(strict)`, exactly the lines of tests/noabort.expect; `clever c
#     --require-noabort`; no C or wasm trap site left (tools/sites.py)
#  2. CRC-32 against zlib; the inflater on zlib's streams; the encoder at levels 0..12
#     decoded by zlib and by Clever, within the bound, rejected one byte short, independent
#     of the workspace's contents (tests/c, from clever-png's)
#  3. differential tests (tests/diff.py), native and under ASan/UBSan: Clever's archives
#     read by Python's zipfile and Info-ZIP unzip; Python's (stored, deflate, zip64,
#     streamed with data descriptors, comment) and Info-ZIP's (-0..-9, -fz, -fd, a pipe)
#     read by Clever; 70,000 entries (zip64 end record); rejections; gzip both ways with
#     Python and the system gzip, multi-member, FEXTRA
#  4. fuzzing: mutated archives and gzip files under ASan/UBSan (no crash, and every
#     accepted entry has the size, CRC and confined name the reader promised); mutated
#     archives against Python's zipfile (tests/fuzzdiff.py: a Clever acceptance is read
#     alike by Python)
#  5. wasm: the LLVM route (clang -O3 -msimd128) and `clever wasm --direct`, validated, no
#     reachable trap check, against fflate 0.8.2 both ways and byte for byte the native
#     build (tests/wasm/check.mjs)
#  6. the package works as a dependency (tests/unit), dist/ regenerates byte for byte, and
#     tests/unit/clever.lock (the trust surface of the zip package) is current
#
# Needs clang, Homebrew LLVM (wasm32), node, python3, zip/unzip/gzip, wabt, and fflate in
# ../bench-clevertools/rivals (FFLATE=path/to/fflate/esm/index.mjs to override). Heavy steps
# take the host lock (tools/heavy.sh). CLEVER_TV=strict. Expected outputs never come from
# the code under test: they are zlib's, Python's, Info-ZIP's, gzip's, fflate's, and the
# inputs themselves.
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
C=tools/clever.sh
OUT=out/test
mkdir -p "$OUT"
full=0; [[ ${1:-} == --full ]] && full=1
fail() { echo "FAIL: $*"; exit 1; }
step() { echo "== $*"; }
DATA=${DATA:-../bench-clevertools/data}
FFLATE=${FFLATE:-$(cd .. && pwd)/bench-clevertools/rivals/node_modules/fflate/esm/index.mjs}
[[ -f $FFLATE ]] || fail "fflate not found (set FFLATE)"
[[ -f $DATA/text-c.txt ]] || fail "test data not found (set DATA)"
ASAN=(-O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=all)
# The host lock is first come, first served and other sessions queue on it: each heavy
# section takes it once (tests/run.sh --section NAME under tools/heavy.sh) instead of per
# command.
H() { if [[ -n ${IN_HEAVY:-} ]]; then "$@"; else tools/heavy.sh "$@"; fi; }
section=""; [[ ${1:-} == --section ]] && section=$2
[[ ${3:-} == --full ]] && full=1
run_section() {
  local a=""; [[ $full == 1 ]] && a=--full
  tools/heavy.sh env IN_HEAVY=1 CLEVER_BIN="${CLEVER_BIN:-}" tests/run.sh --section "$1" $a
}

if [[ -z $section ]]; then run_section obligations; fi
if [[ $section == obligations ]]; then
step "obligations"
$C check src/api.clvr > /dev/null
for f in src/*.clvr; do
  H tools/prove.sh "$f" "$OUT/$(basename "$f" .clvr).proofs.json" > "$OUT/prove.log" 2>&1 \
    || { cat "$OUT/prove.log"; fail "clever prove $f"; }
  if grep -Eq '^(FAILED|failed)|^prove: killed' "$OUT/prove.log"; then cat "$OUT/prove.log"; fail "a proof of $f fails"; fi
  for law in $(grep -E '^unproven' "$OUT/prove.log" | awk '{print $2}'); do
    grep -q "^$f $law " tests/tested_laws.txt || fail "$f: law $law is neither proven nor in tests/tested_laws.txt"
    n=20000; [[ $law == zip_roundtrip || $law == gzip_roundtrip ]] && n=2000
    $C test "$f" --law "$law" --n $n > "$OUT/test.log" 2>&1 || { cat "$OUT/test.log"; fail "$f: law $law fails its test"; }
  done
  laws=$(grep -c '^proven' "$OUT/prove.log" || true)
  tested=$(grep -c '^unproven' "$OUT/prove.log" || true)
  [[ $f == src/api.clvr ]] && grep '^noabort' "$OUT/prove.log" | sed -E 's/ +/ /g' > "$OUT/noabort.txt"
  echo "   $f: $laws laws proven$([[ $tested != 0 ]] && echo ", $tested tested")"
done
$C test tests/unit/laws.clvr --law utf8_ref --n 20000 > "$OUT/test.log" 2>&1 || { cat "$OUT/test.log"; fail "tests/unit/laws.clvr: utf8_ref"; }
echo "   tests/unit/laws.clvr: utf8_ref tested"
diff -u tests/noabort.expect "$OUT/noabort.txt" || fail "the @noabort obligations differ from tests/noabort.expect"
$C c src/api.clvr --require-noabort -o "$OUT/zip.c" > "$OUT/noabort.log" 2>&1 || { cat "$OUT/noabort.log"; fail "--require-noabort"; }
$C header src/api.clvr -o "$OUT/clever_zip.h"
sites=$(python3 -I tools/sites.py src/api.clvr 2>&1 | grep -c '^src/' || true)
[[ $sites == 0 ]] || { python3 -I tools/sites.py src/api.clvr; fail "C trap sites left"; }
wsites=$(python3 -I tools/sites.py src/api.clvr --target wasm 2>&1 | grep -c '^src/' || true)
[[ $wsites == 0 ]] || { python3 -I tools/sites.py src/api.clvr --target wasm; fail "wasm trap sites left"; }
grep -q unsafe src/*.clvr && fail "an unsafe block"
echo "   $(wc -l < tests/noabort.expect | tr -d ' ') exports @noabort(strict), proven; no C or wasm trap site left; no unsafe"

fi
[[ $section == obligations ]] && exit 0
if [[ -z $section ]]; then run_section native; fi
if [[ $section == native ]]; then
step "CRC-32, inflate, deflate (native; CRC also under ASan/UBSan)"
for t in checksums inflate_rt deflate_rt; do clang -O2 -w -I "$OUT" tests/c/$t.c "$OUT/zip.c" -lz -o "$OUT/$t"; done
"$OUT/checksums"
if [[ $full == 1 ]]; then H "$OUT/inflate_rt" | tail -1; else H "$OUT/inflate_rt" --quick | tail -1; fi
H "$OUT/deflate_rt" | tail -1
clang "${ASAN[@]}" -I "$OUT" tests/c/checksums.c "$OUT/zip.c" -lz -o "$OUT/checksums_asan" && "$OUT/checksums_asan" | tail -1

step "differential tests: Python zipfile, Info-ZIP zip/unzip, gzip (native, then ASan/UBSan)"
clang -O2 -w -I "$OUT" tests/c/zipcli.c "$OUT/zip.c" -o "$OUT/zipcli"
clang "${ASAN[@]}" -I "$OUT" tests/c/zipcli.c "$OUT/zip.c" -o "$OUT/zipcli_asan"
q=--quick; [[ $full == 1 ]] && q=
H python3 -I tests/diff.py "$OUT/zipcli" "$OUT/diff" "$DATA" $q
H python3 -I tests/diff.py "$OUT/zipcli_asan" "$OUT/diff-asan" "$DATA" --quick | tail -1

step "fuzzing (ASan/UBSan; against Python's zipfile)"
# small archives, so that mutations land in headers more than in data
seeds=$(ls "$OUT"/diff/py-*.zip "$OUT"/diff/infozip-fd.zip "$OUT"/diff/good.zip)
python3 -I - "$OUT/seeds" <<'PY'
import io, os, sys, zipfile
d = sys.argv[1]; os.makedirs(d, exist_ok=True)
for i, (comp, f64) in enumerate([(0, False), (8, False), (8, True), (0, True)]):
    b = io.BytesIO()
    with zipfile.ZipFile(b, "w") as z:
        for name, data in [("a.txt", b"hello " * 40), ("d/", b""), ("b", bytes(range(200)))]:
            zi = zipfile.ZipInfo(name, (2021, 1, 1, 0, 0, 0)); zi.compress_type = comp if name != "d/" else 0
            if name.endswith("/"): z.writestr(zi, b"")
            else:
                with z.open(zi, "w", force_zip64=f64) as w: w.write(data)
    open(f"{d}/s{i}.zip", "wb").write(b.getvalue())
PY
nz=20000; ng=5000; nd=3000
[[ $full == 1 ]] && { nz=200000; ng=50000; nd=20000; }
seed=$(date +%s)
H "$OUT/zipcli_asan" fuzz "$seed" "$nz" "$OUT"/seeds/*.zip "$OUT/diff/good.zip" | tail -1
H "$OUT/zipcli_asan" fuzzgz "$seed" "$ng" "$OUT/diff/mm.gz" "$OUT/diff/fx.gz" "$OUT/diff/g-empty-1.gz" | tail -1
H python3 -I -W ignore tests/fuzzdiff.py "$OUT/zipcli" "$OUT/fuzzdiff" "$seed" "$nd"

fi
[[ $section == native ]] && exit 0
step "wasm: the LLVM route and clever wasm --direct"
CLEVER_WASM_CFLAGS="-O3 -msimd128" $C wasm src/api.clvr --via-c --require-noabort -o "$OUT/zip.llvm.wasm" > /dev/null
$C wasm src/api.clvr --direct --require-noabort -o "$OUT/zip.direct.wasm" > /dev/null
wasm-validate "$OUT/zip.direct.wasm"
wasm-validate --enable-all "$OUT/zip.llvm.wasm"
python3 -I tools/wasm_traps.py "$OUT/zip.direct.wasm" > /dev/null || { python3 -I tools/wasm_traps.py "$OUT/zip.direct.wasm"; fail "reachable trap check in direct wasm"; }
python3 -I tools/wasm_traps.py "$OUT/zip.llvm.wasm" > /dev/null || { python3 -I tools/wasm_traps.py "$OUT/zip.llvm.wasm"; fail "reachable trap check in llvm wasm"; }
"$OUT/zipcli" zip "$OUT/native.zip" 6 "text-c.txt=$DATA/text-c.txt" "photo.jpg=$DATA/photo-1080p.jpg"
"$OUT/zipcli" gzip "$DATA/text-c.txt" "$OUT/native.gz" 6 text-c.txt
# --no-maglev: node 24.14.1 can hang at exit in MaglevCompiler (clever-png's note)
node --no-maglev tests/wasm/check.mjs "$FFLATE" "$DATA" "$OUT/native.zip" "$OUT/native.gz" "$OUT/zip.llvm.wasm,$OUT/zip.direct.wasm"

step "the package as a dependency; dist/ and clever.lock are current"
[[ $($C run tests/unit/surface.clvr roundtrip 2>&1 | tail -1) == 0 ]] || fail "tests/unit/surface.clvr: the round trip through the public functions"
tools/dist.sh "$OUT/dist" > /dev/null
for f in clever_zip.c clever_zip.h clever_zip.wasm clever_zip.direct.wasm; do
  cmp -s "$OUT/dist/$f" "dist/$f" || fail "dist/$f differs from what the sources and this compiler give: run tools/dist.sh"
done
if ! $C lock tests/unit > "$OUT/lock.log" 2>&1; then
  grep -qv '^toolchain:' "$OUT/lock.log" && { cat "$OUT/lock.log"; fail "clever.lock differs from the zip package: review, then clever lock tests/unit --accept"; }
  echo "   note: the compiler differs from the one clever.lock was accepted with"
fi
echo "   dist/ regenerates byte for byte; tests/unit/clever.lock's zip surface matches"
echo "== all passed"
