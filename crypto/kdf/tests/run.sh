#!/usr/bin/env bash
# The gate: everything that must hold before a commit (README.md, "Build and verify").
#
#   tests/run.sh            the fast tier (every step; sampled laws and OpenSSL cases: few)
#   tests/run.sh --full     the same with more samples: 300 inputs per tested law, 200 random
#                           cases per function against OpenSSL
#
#  1. obligations: `clever check` and `clever fmt --check` of every source; `clever prove` of
#     every file (each law proven, or listed in tests/tested_laws.txt and passing
#     `clever test`; the list names no other law; tests/prover.sh: a prover that dies or
#     reports too little is a failure) and `clever laws --vacuity` of every file
#     under src/hash/; every export (src/api.clvr)
#     `@noabort(strict)`, exactly the lines of tests/noabort.expect;
#     `clever c --require-noabort`; no `unsafe` in src/
#  2. secrets: `clever secrets` of every file; the declassify sites (`clever gate`) are exactly
#     tests/declassify.expect
#  3. CleverLang tests: tests/kat/ (a program with its own clever.toml) reads every record of
#     tests/vectors/*.tv through the Fs capability; tests/refusals/ checks every refusal of
#     docs/DESIGN.md, "Refusals" (main.clvr, and limits.c through the C ABI for the lengths
#     no buffer reaches)
#  4. OpenSSL: random cases written as .tv records with `openssl mac` and `openssl kdf`,
#     then read by tests/kat/ like the published vectors
#  5. include/clever_kdf.h is what tools/dist.sh makes of the sources now
#
# Needs a C compiler and OpenSSL 3 or newer on PATH. Heavy steps take the
# host lock (tools/heavy.sh). CLEVER_TV=strict: a function the translation validator
# rejects is an error. Expected outputs never come from the code under test: they are the
# RFCs' vectors, the Python and OpenSSL 4.1.0 values recorded with them
# (tests/vectors/README.md), and OpenSSL's in step 4.
# The programs of steps 3 and 4 hold secret computations in several modules and are built with the
# default codegen units: CleverLang 0.4.2 failed to build such an executable unless it was given
# --cgu 1 ("use of undefined value '@clv.stack.scrub'"), 0.4.3 does not; they are the test of it.
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
C=tools/clever.sh
OUT=out/test
mkdir -p "$OUT"
full=0; [[ ${1:-} == --full ]] && full=1
fail() { echo "FAIL: $*"; exit 1; }
step() { echo "== $*"; }
SRCS="src/kdf.clvr src/api.clvr src/hash/hkdf.clvr src/hash/hmac.clvr src/hash/pbkdf2.clvr src/hash/sha2.clvr"
EXPORTING="src/api.clvr"
nlaw=20; ncase=20; [[ $full == 1 ]] && { nlaw=300; ncase=200; }

step "obligations"
for f in $SRCS; do $C check "$f" > /dev/null || fail "clever check $f"; done
tfiles=$(ls tests/*/*.clvr 2> /dev/null || true)
$C fmt --check $SRCS $tfiles || fail "clever fmt --check: run clever fmt on the files above"
tests/prover.sh src/hash/hkdf.clvr "$OUT/prover" || fail "tests/prover.sh: tools/prove.sh takes a broken report for a proof"
: > "$OUT/noabort.txt"
: > "$OUT/tested.txt"
for f in $SRCS; do
  log="$OUT/$(basename "$f" .clvr).prove.log"
  tools/heavy.sh tools/prove.sh "$f" "$OUT/$(basename "$f" .clvr).proofs.json" > "$log" 2>&1 \
    || { cat "$log"; fail "clever prove $f"; }
  if grep -Eq '^(FAILED|failed)|^prove: killed' "$log"; then cat "$log"; fail "a proof of $f fails"; fi
  case $f in src/hash/*) $C laws "$f" --vacuity -n 100 --seed 1 > "$OUT/$(basename "$f" .clvr).vacuity.log" \
    || fail "clever laws --vacuity $f";; esac
  tested=0
  for law in $(grep -E '^unproven' "$log" | awk '{print $2}'); do
    grep -q "^$f $law\( \|$\)" tests/tested_laws.txt \
      || fail "$f: law $law is neither proven nor in tests/tested_laws.txt"
    $C test "$f" --law "$law" --n "$nlaw" > "$OUT/test.log" 2>&1 \
      || { cat "$OUT/test.log"; fail "$f: law $law fails its test (tests/tested_laws.txt)"; }
    echo "$f $law" >> "$OUT/tested.txt"
    tested=$((tested + 1))
  done
  nlaws=$(sed -n 's/^\([0-9][0-9]*\) laws;.*/\1/p' "$log")
  nproven=$(grep -c '^proven' "$log" || true)
  [[ $((nproven + tested)) == "${nlaws:-0}" ]] \
    || fail "$f: ${nlaws:-0} laws, but $nproven proven and $tested tested"
  grep '^noabort' "$log" | sed -E 's/ +/ /g' >> "$OUT/noabort.txt" || true
  echo "   $f: $nproven laws proven, $tested tested"
done
grep -v '^#' tests/tested_laws.txt | awk '{ print $1, $2 }' | sort | diff -u - <(sort "$OUT/tested.txt") \
  || fail "tests/tested_laws.txt lists a law that is proven or gone"
diff -u tests/noabort.expect "$OUT/noabort.txt" || fail "the @noabort obligations differ from tests/noabort.expect"
ne=$(cat $EXPORTING | grep -c '^export fun')
na=$(cat $EXPORTING | grep -B1 '^export fun' | grep -c '^@noabort(strict)$')
[[ $ne == "$na" ]] || fail "$((ne - na)) of $ne exports are not @noabort(strict)"
for f in $EXPORTING; do
  $C c "$f" --require-noabort -o "$OUT/$(basename "$f" .clvr).c" > "$OUT/noabort.log" 2>&1 \
    || { cat "$OUT/noabort.log"; fail "--require-noabort $f"; }
done
if grep -nE '\bunsafe\b' $SRCS | grep -vE '^[^:]+:[0-9]+:\s*//'; then fail "unsafe in src/"; fi
echo "   $ne exports @noabort(strict), proven; no unsafe"

step "secrets"
for f in $SRCS; do
  $C secrets "$f" > "$OUT/secrets.log" 2>&1 || { cat "$OUT/secrets.log"; fail "clever secrets $f"; }
done
# `clever secrets` labels a site reached through an import with the importing file's path, so
# the sites are compared by `clever gate`, which names each by its module path (SPEC-v3 8.10).
$C gate src/api.clvr --declassify tests/declassify.expect -o "$OUT/receipt.json" \
  > "$OUT/gate.log" 2>&1 || { cat "$OUT/gate.log"; fail "clever gate src/api.clvr"; }
grep -qE '^declassify +pass ' "$OUT/gate.log" \
  || { cat "$OUT/gate.log"; fail "the declassify sites differ from tests/declassify.expect"; }
echo "   clever secrets clean; $(wc -l < tests/declassify.expect | tr -d ' ') audited declassify site"

# kat LOG FILE..: the vector program on the given .tv files, run from the package root (a
# native program opens paths relative to its working directory, and refuses `..`). It
# prints `records N`, N the records it read, which must be every record of the files.
kat() {
  local log=$1 want
  shift
  [[ -f tests/kat/main.clvr ]] || fail "tests/kat/main.clvr is missing (docs/DESIGN.md, \"Tests\")"
  [[ -x $OUT/kat/kat ]] || (cd tests/kat && "../../$C" build --no-lock -o "../../$OUT/kat") \
    > "$OUT/kat.build.log" 2>&1 || { cat "$OUT/kat.build.log"; fail "clever build tests/kat"; }
  "$OUT/kat/kat" "$@" > "$log" 2>&1 || { cat "$log"; fail "tests/kat on $*"; }
  want=$(cat "$@" | grep -c '^name = ')
  grep -qx "records $want" "$log" || { cat "$log"; fail "tests/kat did not read all $want records of $*"; }
}

step "CleverLang tests"
rm -rf "$OUT/kat" "$OUT/refusals"   # never a binary of an earlier run: src/ may have changed
for d in kat refusals; do
  [[ -f tests/$d/main.clvr ]] || fail "tests/$d/main.clvr is missing: the test program of docs/DESIGN.md, \"Tests\""
done
kat "$OUT/kat.log" tests/vectors/hmac_sha256.tv tests/vectors/hkdf_sha256.tv \
  tests/vectors/pbkdf2_sha256.tv tests/vectors/scram_sha256.tv
tail -1 "$OUT/kat.log" | sed 's/^/   kat: /'
(cd tests/refusals && "../../$C" build --no-lock -o "../../$OUT/refusals") > "$OUT/refusals.build.log" 2>&1 \
  || { cat "$OUT/refusals.build.log"; fail "clever build tests/refusals"; }
"$OUT/refusals/refusals" > "$OUT/refusals.log" 2>&1 || { cat "$OUT/refusals.log"; fail "tests/refusals"; }
tail -1 "$OUT/refusals.log" | sed 's/^/   refusals: /'
# The limits no buffer can reach (2^61 bytes, 2^37 bytes): limits.c passes those lengths with
# pointers into pages mapped PROT_NONE, so an export that touches a byte before refusing
# faults instead of passing.
[[ -f tests/refusals/limits.c ]] || fail "tests/refusals/limits.c is missing: the C refusal test of docs/DESIGN.md, \"Tests\""
tools/dist.sh "$OUT/c" > /dev/null
cc -std=c11 -O1 -Wall -Wextra -Werror -I "$OUT/c" -o "$OUT/limits" tests/refusals/limits.c \
  "$OUT/c/clever_kdf.c" > "$OUT/limits.log" 2>&1 \
  || { cat "$OUT/limits.log"; fail "cc tests/refusals/limits.c"; }
"$OUT/limits" > "$OUT/limits.log" 2>&1 || { cat "$OUT/limits.log"; fail "tests/refusals/limits.c"; }
tail -1 "$OUT/limits.log" | sed 's/^/   limits: /'

step "against OpenSSL"
openssl version 2> /dev/null | grep -qE '^OpenSSL [3-9]' || fail "OpenSSL 3 or newer is not on PATH (openssl kdf)"
rnd() { od -An -tu4 -N4 /dev/urandom | tr -d ' '; }                  # a random 32-bit number
hexof() { [[ $1 == 0 ]] && return; od -An -v -tx1 -N"$1" /dev/urandom | tr -d ' \n'; }
bin() { printf '%b' "$(printf %s "$1" | sed 's/../\\x&/g')"; }        # hex to bytes
ohex() { od -An -v -tx1 | tr -d ' \n'; }
mac() { bin "$2" | openssl mac -digest SHA256 -macopt "hexkey:$1" -binary HMAC | ohex; }
hkdf() { openssl kdf -keylen "$4" -kdfopt digest:SHA256 -kdfopt "hexkey:$1" -kdfopt "hexsalt:$2" \
  -kdfopt "hexinfo:$3" -kdfopt "mode:$5" -binary HKDF | ohex; }
pbkdf2() { openssl kdf -keylen "$4" -kdfopt digest:SHA256 -kdfopt "hexpass:$1" -kdfopt "hexsalt:$2" \
  -kdfopt "iter:$3" -binary PBKDF2 | ohex; }
{ for i in $(seq 1 "$ncase"); do
    k=$(hexof $(($(rnd) % 150))); m=$(hexof $(($(rnd) % 300)))
    printf 'name = openssl-hmac-%s\nsource = openssl\nkey = %s\nmsg = %s\nout = %s\n\n' "$i" "$k" "$m" "$(mac "$k" "$m")"
  done; } > "$OUT/openssl_hmac.tv"
{ for i in $(seq 1 "$ncase"); do
    ikm=$(hexof $(($(rnd) % 100 + 1))); s=$(hexof $(($(rnd) % 100))); inf=$(hexof $(($(rnd) % 1200)))
    n=$(($(rnd) % 600 + 1))
    printf 'name = openssl-hkdf-%s\nsource = openssl\nikm = %s\nsalt = %s\ninfo = %s\nlen = %s\nprk = %s\nokm = %s\n\n' \
      "$i" "$ikm" "$s" "$inf" "$n" "$(hkdf "$ikm" "$s" "$inf" 32 EXTRACT_ONLY)" \
      "$(hkdf "$ikm" "$s" "$inf" "$n" EXTRACT_AND_EXPAND)"
  done; } > "$OUT/openssl_hkdf.tv"
{ for i in $(seq 1 "$ncase"); do
    p=$(hexof $(($(rnd) % 130))); s=$(hexof $(($(rnd) % 70))); c=$(($(rnd) % 50 + 1)); n=$(($(rnd) % 100 + 1))
    printf 'name = openssl-pbkdf2-%s\nsource = openssl\npassword = %s\nsalt = %s\niterations = %s\nlen = %s\nout = %s\n\n' \
      "$i" "$p" "$s" "$c" "$n" "$(pbkdf2 "$p" "$s" "$c" "$n")"
  done; } > "$OUT/openssl_pbkdf2.tv"
kat "$OUT/openssl.log" "$OUT/openssl_hmac.tv" "$OUT/openssl_hkdf.tv" "$OUT/openssl_pbkdf2.tv"
tail -1 "$OUT/openssl.log" | sed "s/^/   $ncase cases per function: /"

step "include/ is current"
[[ -f include/clever_kdf.h ]] || fail "include/clever_kdf.h is missing: run tools/dist.sh"
tools/dist.sh "$OUT/dist" > /dev/null
cmp -s "$OUT/dist/clever_kdf.h" include/clever_kdf.h \
  || fail "include/clever_kdf.h differs from what the sources and this compiler give: run tools/dist.sh"
echo "   include/ regenerates byte for byte"
echo "== ok"
