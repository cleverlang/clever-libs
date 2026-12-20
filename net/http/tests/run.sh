#!/usr/bin/env bash
# The gate: everything that must hold before a commit (README.md, "Tests").
#
#   tests/run.sh            the fast tier (a few minutes once proofs are cached)
#   tests/run.sh --full     the long differential runs: 600,000 heads and chunked bodies, 30,000
#                           HPACK connections (with their mutated blocks), 200,000 wasm inputs
#
#  1. obligations: `clever check`; `clever prove` of every module: every law proven by the
#     kernel (cached in out/prove-cache) except those tests/tested_laws.txt lists, which
#     `clever test` checks; the exports' @noabort obligations exactly tests/noabort.expect;
#     `clever c --require-noabort`; no trap site on C or wasm (tools/sites.py)
#  2. the tables are what tools/gen_tables.py makes of RFC 7541's text, the HPACK vectors what
#     tests/rfc_vectors.py extracts (when out/rfc has the RFC: tools/fetch_rfc.sh)
#  3. RFC 7541 Appendix C (tests/c/hpack_rfc.c, ASan/UBSan): decoded, encoded byte for byte,
#     table sizes; nghttp2 decodes Clever's blocks and Clever nghttp2's
#  4. the hand-written cases (tests/c/cases.c, ASan/UBSan): RFC 9112 heads and smuggling
#     vectors, chunked bodies split every way; the references' verdicts on the heads
#  5. differential fuzzing under ASan/UBSan (tests/c/dfuzz.c): heads against
#     picohttpparser, httparse and llhttp, every head replayed against the model
#     (tests/model.py); chunked bodies against picohttpparser, llhttp and httparse; HPACK
#     against nghttp2 and h2
#  6. wasm: the LLVM route and `clever wasm --direct` give native Clever's results on every
#     input of tests/c/replay.c (node --no-maglev)
#  7. dist/ is what tools/dist.sh makes of the sources now, and compiles with -Wall -Wextra
#
# Needs clang, node, python3, cargo, Homebrew's libnghttp2, and the references of
# tools/fetch_refs.sh (picohttpparser, llhttp). Heavy steps take the host lock
# (tools/heavy.sh). CLEVER_TV=strict: a function the translation validator rejects is an
# error. Expected outputs never come from the code under test: they are the RFCs' examples,
# the hand-written cases, the references and the model.
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
C=tools/clever.sh
OUT=out/test
mkdir -p "$OUT"
full=0; [[ ${1:-} == --full ]] && full=1
fail() { echo "FAIL: $*"; exit 1; }
step() { echo "== $*"; }
NG_INC=${NG_INC:-/opt/homebrew/include}
NG_LIB=${NG_LIB:-/opt/homebrew/lib}
[[ -f $NG_INC/nghttp2/nghttp2.h ]] || fail "libnghttp2 is needed (brew install libnghttp2)"
tools/fetch_refs.sh > /dev/null
LL=out/ref/llhttp

step "obligations"
$C check src/api.clvr > /dev/null
for f in src/laws.clvr src/huff_laws.clvr; do
  tools/heavy.sh tools/prove.sh "$f" "$OUT/$(basename "$f" .clvr).proofs.json" > "$OUT/prove.log" 2>&1 \
    || { cat "$OUT/prove.log"; fail "clever prove $f"; }
  grep -q '^FAILED' "$OUT/prove.log" && { grep '^FAILED' "$OUT/prove.log"; fail "a law of $f failed"; }
  for law in $(awk '/^unproven/ {print $2}' "$OUT/prove.log"); do
    grep -q "^$f $law\$" tests/tested_laws.txt || fail "$f: law $law is neither proven nor listed in tests/tested_laws.txt"
    $C test "$f" --law "$law" --n 20000 > "$OUT/test.log" 2>&1 || { cat "$OUT/test.log"; fail "clever test $f --law $law"; }
  done
  echo "   $f: $(grep -c '^proven' "$OUT/prove.log") laws proven, $(grep -c '^unproven' "$OUT/prove.log" || true) tested"
done
tools/heavy.sh tools/prove.sh src/api.clvr "$OUT/api.proofs.json" > "$OUT/prove.log" 2>&1 || { cat "$OUT/prove.log"; fail "clever prove src/api.clvr"; }
grep '^noabort' "$OUT/prove.log" | sed -E 's/ +/ /g' | diff -u tests/noabort.expect - || fail "the @noabort obligations differ from tests/noabort.expect"
$C c src/api.clvr --require-noabort -o "$OUT/clever_http.c" > "$OUT/noabort.log" 2>&1 || { cat "$OUT/noabort.log"; fail "--require-noabort"; }
for target in c wasm; do
  sites=$(python3 tools/sites.py src/api.clvr --target $target 2>&1 | grep -c '^src/' || true)
  [[ $sites == 0 ]] || { python3 tools/sites.py src/api.clvr --target $target; fail "trap sites left ($target)"; }
done
grep -n '^\s*unsafe\|unsafe {\|unsafe fun' src/*.clvr && fail "unsafe in src/"
echo "   every export @noabort(strict); no trap site on C or wasm; no unsafe"
$C header src/api.clvr -o "$OUT/clever_http.h"

step "tables and vectors from RFC 7541"
if [[ -s out/rfc/rfc7541.txt ]]; then
  python3 -I tools/gen_tables.py out/rfc/rfc7541.txt --check || fail "src/tables.clvr or src/huff_tables.clvr is not what tools/gen_tables.py makes"
  python3 -I tests/rfc_vectors.py out/rfc/rfc7541.txt --check || fail "tests/vectors/rfc7541_c.txt is not what tests/rfc_vectors.py makes"
  echo "   generated tables and vectors current"
else
  echo "   note: out/rfc/rfc7541.txt missing (tools/fetch_rfc.sh): not checked"
fi

bench/rust/build.sh out/rust > /dev/null
ASAN=(-O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=all)
REFS=(-I "$OUT" -I out/ref -I "$LL/include" -I "$NG_INC" out/ref/picohttpparser.c "$LL/src/llhttp.c" "$LL/src/api.c"
      "$LL/src/http.c" out/rust/refshim.o -L "$NG_LIB" -lnghttp2)

step "RFC 7541 Appendix C (ASan/UBSan)"
clang "${ASAN[@]}" -DWITH_NGHTTP2 -I "$OUT" -I "$NG_INC" tests/c/hpack_rfc.c "$OUT/clever_http.c" -L "$NG_LIB" -lnghttp2 -o "$OUT/hpack_rfc"
"$OUT/hpack_rfc" tests/vectors/rfc7541_c.txt

step "cases: RFC 9112 heads, smuggling vectors, chunked bodies (ASan/UBSan)"
clang "${ASAN[@]}" tests/c/cases.c "$OUT/clever_http.c" "${REFS[@]}" -o "$OUT/cases"
"$OUT/cases" h1 tests/cases/h1.txt "$OUT/h1-refs.txt"
"$OUT/cases" chunked tests/cases/chunked.txt

step "differential fuzzing (ASan/UBSan)"
clang "${ASAN[@]}" -DWITH_NGHTTP2 tests/c/dfuzz.c "$OUT/clever_http.c" "${REFS[@]}" -o "$OUT/dfuzz"
iters=50000; conns=3000; [[ $full == 1 ]] && { iters=300000; conns=30000; }
fdir="$OUT/fuzz-$(date +%s)"; mkdir -p "$fdir/h1" "$fdir/chunked" "$fdir/hpack"
check_crash() { [[ ! -e $1/reference-crash.bin ]] || fail "a reference crashed: quarantine $1/reference-crash.bin (README, responsible disclosure)"; }
tools/heavy.sh "$OUT/dfuzz" h1 1 "$iters" "$fdir/h1" tests/cases/h1.txt > "$OUT/fuzz-h1.log" || { cat "$OUT/fuzz-h1.log"; check_crash "$fdir/h1"; fail "h1 fuzzing"; }
grep -v '^ ' "$OUT/fuzz-h1.log"
check_crash "$fdir/h1"
python3 -I tests/model.py "$fdir/h1/verdicts.bin" | cut -c1-120 || fail "a head where Clever and the model differ"
tools/heavy.sh "$OUT/dfuzz" chunked 1 "$iters" "$fdir/chunked" tests/cases/chunked.txt || { check_crash "$fdir/chunked"; fail "chunked fuzzing"; }
check_crash "$fdir/chunked"
tools/heavy.sh "$OUT/dfuzz" hpack 1 "$conns" "$fdir/hpack" || { check_crash "$fdir/hpack"; fail "hpack fuzzing"; }
check_crash "$fdir/hpack"

step "wasm: the LLVM route and clever wasm --direct"
$C wasm src/api.clvr --require-noabort -o "$OUT/http.llvm.wasm" > /dev/null
$C wasm src/api.clvr --require-noabort --direct -o "$OUT/http.direct.wasm" > /dev/null
command -v wasm-validate > /dev/null && wasm-validate "$OUT/http.direct.wasm"
clang -O2 -w -I "$OUT" tests/c/replay.c "$OUT/clever_http.c" -o "$OUT/replay"
winputs=20000; [[ $full == 1 ]] && winputs=200000
"$OUT/replay" gen 1 "$winputs" "$OUT/winputs.bin" tests/cases/h1.txt tests/cases/chunked.txt
"$OUT/replay" run "$OUT/winputs.bin" "$OUT/wresults.bin" > /dev/null
tools/heavy.sh node --no-maglev tests/wasm/wcheck.mjs "$OUT/http.llvm.wasm,$OUT/http.direct.wasm" "$OUT/winputs.bin" "$OUT/wresults.bin"

step "dist/ is current"
tools/dist.sh "$OUT/dist" > /dev/null
for f in clever_http.c clever_http.h clever_http.wasm; do
  cmp -s "$OUT/dist/$f" "dist/$f" || fail "dist/$f differs from what the sources and this compiler give: run tools/dist.sh"
done
clang -O2 -Wall -Wextra -Werror -c dist/clever_http.c -I dist -o "$OUT/dist.o" 2> "$OUT/dist-warnings.log" || { head "$OUT/dist-warnings.log"; fail "dist/clever_http.c does not compile cleanly"; }
echo "   dist/ regenerates byte for byte and compiles with -Wall -Wextra -Werror"
echo "== all passed"
