#!/usr/bin/env bash
# The gate: everything that must hold before a commit.
#
#   tests/run.sh            the fast tier
#   tests/run.sh --full     + 600,000 fuzz cases under ASan/UBSan, 20,000 interop rounds, the
#                             mutation tests
#
#  1. obligations: no `unsafe` in src/; `clever check`; every law of src/laws.clvr and
#     src/huff_laws.clvr proven, none unproven; the @noabort obligations exactly as
#     tests/noabort.expect; `--require-noabort` for C and wasm under strict translation
#     validation; no trap site in the package on either target (tools/sites.py)
#  2. tools/dist.sh: include/ regenerates byte for byte; no trap or heap token in clever_quic.c outside comments,
#     no trap instruction in its object, nothing undefined but memory primitives; no
#     `unreachable` and no import in clever_quic.wasm
#  3. generated sources: the tables come out of the RFC texts and gate lists again
#  4. secrets: every `declassify` is one tests/declassify.expect lists
#  5. vectors: RFC 9001 Appendix A; random packets against OpenSSL; -O2 with the AES and PMULL
#     instructions, ASan/UBSan, and -DCLEVER_NO_HW (the intrinsics' constant-time reference bodies)
#  6. the RFCs' rules one by one (tests/c/rules.c); recovery against a reference model, -O2 and ASan/UBSan
#  7. interop with quiche 0.30.1, -O2 and ASan/UBSan on our side
#  8. fuzzing under ASan/UBSan; the same cases in the wasm module
#
# Needs clang, node, python3, wasm2wat (wabt), cargo, cmake (BoringSSL) and OpenSSL 3. Expected
# outputs never come from the code under test.
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
C=tools/clever.sh
OUT=out/test
O=${OPENSSL_ROOT:-/opt/homebrew/opt/openssl@3}
mkdir -p "$OUT"
full=0; [[ ${1:-} == --full ]] && full=1
fail() { echo "FAIL: $*"; exit 1; }
step() { echo "== $*"; }
SAN="-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -w"
RL="-lc++ -framework Security -framework CoreFoundation"

step "obligations"
if awk '{ sub(/\/\/.*/, ""); if (/(^|[^A-Za-z_])unsafe([^A-Za-z_]|$)/) { print FILENAME ":" FNR ": " $0; f = 1 } } END { exit !f }' src/*.clvr; then fail "unsafe in src/"; fi
$C check src/api.clvr > /dev/null
for f in laws huff_laws; do
  tools/heavy.sh tools/prove.sh src/$f.clvr "$OUT/$f.proofs.json" > "$OUT/$f.log" 2>&1 || { cat "$OUT/$f.log"; fail "clever prove src/$f.clvr"; }
  grep -Eq '^(FAILED|failed|unproven|assumed|tested)' "$OUT/$f.log" && { cat "$OUT/$f.log"; fail "a law is not proven"; }
  laws=$(grep -c '^law ' src/$f.clvr); kern=$(grep -c '^proven (clever kernel)' "$OUT/$f.log")
  [[ $kern == "$laws" ]] || fail "src/$f.clvr: $laws laws, $kern proven"
  echo "   src/$f.clvr: $laws laws, all proven by Clever's kernel"
done
$C c src/api.clvr --freestanding --require-noabort -o "$OUT/quic.c" > "$OUT/noabort.log" 2>&1 || { grep -v proven "$OUT/noabort.log"; fail "--require-noabort (C)"; }
$C prove src/api.clvr -o "$OUT/api.json" > "$OUT/api.log" 2>&1 || { cat "$OUT/api.log"; fail "clever prove src/api.clvr"; }
grep '^noabort' "$OUT/api.log" | sed -E 's/ +/ /g' | diff -u tests/noabort.expect - || fail "the @noabort obligations differ from tests/noabort.expect"
for target in c wasm; do
  s=$(python3 -I tools/sites.py src/api.clvr --target $target 2>&1); [[ $s == "no trap sites" ]] || { echo "$s"; fail "trap sites ($target)"; }
done
exports=$(wc -l < tests/noabort.expect | tr -d ' ')
echo "   $exports exports @noabort(strict): proven; 0 trap sites (C and wasm); 0 unsafe"

step "generated code and include/"
tools/dist.sh "$OUT/dist" > "$OUT/dist.log" 2>&1 || { cat "$OUT/dist.log"; fail "tools/dist.sh"; }
cmp -s "$OUT/dist/clever_quic.h" include/clever_quic.h || fail "include/clever_quic.h differs from what the sources and this compiler give: run tools/dist.sh"
tokens=$(python3 -I tools/c_tokens.py "$OUT/dist/clever_quic.c") || fail "trap tokens in $OUT/dist/clever_quic.c: $tokens"
read -r traps heap <<< "$tokens"
[[ $traps == 0 && $heap == 0 ]] || fail "$OUT/dist/clever_quic.c holds $traps trap and $heap heap tokens"
clang -O2 -fno-stack-protector -w -c "$OUT/dist/clever_quic.c" -o "$OUT/q.nsp.o"
otool -tv "$OUT/q.nsp.o" > "$OUT/q.asm"
[[ $(grep -cw ret "$OUT/q.asm") -gt 35 ]] || fail "the disassembly is empty"
brk=$(grep -cwE 'brk|udf' "$OUT/q.asm" || true)
[[ $brk == 0 ]] || fail "$brk trap instructions in the object"
undef=$(nm -u "$OUT/q.nsp.o" | grep -vwE '_memcpy|_memset|_bzero|_memmove|___chkstk_darwin' || true)
[[ -z $undef ]] || fail "undefined symbols: $undef"
wat=$(wasm2wat "$OUT/dist/clever_quic.wasm")
[[ $(grep -c '(export "quic_' <<< "$wat") == "$exports" ]] || fail "clever_quic.wasm does not have $exports quic_ exports"
un=$(grep -c unreachable <<< "$wat" || true); im=$(grep -c '(import' <<< "$wat" || true)
[[ $un == 0 && $im == 0 ]] || fail "$OUT/dist/clever_quic.wasm: $un unreachable, $im imports"
echo "   current; clever_quic.c: $traps trap tokens, $heap heap tokens, $brk trap instructions in its object; clever_quic.wasm: $un unreachable, $im imports"

step "references and generated sources"
tools/fetch_refs.sh quiche > "$OUT/refs.log" 2>&1 || { cat "$OUT/refs.log"; fail "tools/fetch_refs.sh"; }
python3 -I tools/gen_qpack.py out/ref/rfc9204.txt | cmp -s - src/qpack_tables.clvr || fail "src/qpack_tables.clvr is stale"
python3 -I tools/vectors.py out/ref/rfc9001.txt | cmp -s - tests/vectors/rfc9001.txt || fail "tests/vectors/rfc9001.txt is stale"
echo "   the static table and the vectors come out again"

step "secrets"
python3 -I tools/declassify.py src | diff -u tests/declassify.expect - || fail "the declassifications differ from tests/declassify.expect"
$C secrets src/api.clvr > "$OUT/secrets.log" 2>&1 || { cat "$OUT/secrets.log"; fail "clever secrets"; }
echo "   $(wc -l < tests/declassify.expect | tr -d ' ') functions declassify, each listed"

clang -O2 -w -c "$OUT/dist/clever_quic.c" -o "$OUT/q.o"
clang $SAN -c "$OUT/dist/clever_quic.c" -o "$OUT/q.san.o"
clang -O2 -w -DCLEVER_NO_HW -c "$OUT/dist/clever_quic.c" -o "$OUT/q.nohw.o"
aese=$(otool -tv "$OUT/q.o" | grep -cw aese || true); pmull=$(otool -tv "$OUT/q.o" | grep -cwE 'pmull2?' || true)
nohw=$(otool -tv "$OUT/q.nohw.o" | grep -cwE 'aese|pmull2?' || true)
[[ $aese -gt 0 && $pmull -gt 0 && $nohw == 0 ]] || fail "AES/PMULL instructions: $aese aese, $pmull pmull; $nohw in the CLEVER_NO_HW build"

step "vectors"
for v in "-O2 -w:q.o:vectors:4000" "$SAN:q.san.o:vectors-san:1200" "-O2 -w:q.nohw.o:vectors-nohw:1200"; do
  IFS=: read -r fl ob ex n <<< "$v"
  clang $fl -Iinclude -Itests/c -I$O/include tests/c/vectors.c "$OUT/$ob" $O/lib/libcrypto.a -o "$OUT/$ex"
  "$OUT/$ex" tests/vectors/rfc9001.txt $n
done

step "rules and recovery"
clang -O2 -w -Iinclude -Itests/c tests/c/rules.c "$OUT/q.o" -o "$OUT/rules"; "$OUT/rules"
clang $SAN -Iinclude -Itests/c tests/c/rules.c "$OUT/q.san.o" -o "$OUT/rules-san"; "$OUT/rules-san"
clang -O2 -w -Iinclude -Itests/c tests/c/recovery.c "$OUT/q.o" -o "$OUT/recovery"; "$OUT/recovery"
clang $SAN -Iinclude -Itests/c tests/c/recovery.c "$OUT/q.san.o" -o "$OUT/recovery-san"; "$OUT/recovery-san"

step "connection and dynamic QPACK (native and wasm)"
clang $SAN -Iinclude tests/c/engine.c "$OUT/q.san.o" -o "$OUT/engine-san"
"$OUT/engine-san"
# A separate freestanding client shares the distribution module's memory.
# Only the client imports functions, and only the distribution is shipped.
WASM_CC=${WASM_CC:-$(brew --prefix llvm)/bin/clang}
"$WASM_CC" --target=wasm32 -ffreestanding -nostdlib -O2 -Iinclude tests/c/engine.c \
  -Wl,--global-base=1048576,--allow-undefined,--import-memory,--no-entry,--export=run -o "$OUT/engine.wasm"
node tests/wasm/engine.mjs "$OUT/dist/clever_quic.wasm" "$OUT/engine.wasm"

step "interop with quiche"
tools/heavy.sh bench/rust/build.sh out/rust > "$OUT/rust.log" 2>&1 || { tail -20 "$OUT/rust.log"; fail "cargo build"; }
CERT="out/ref/quiche/examples/cert.crt out/ref/quiche/examples/cert.key"
rounds=2000; [[ $full == 1 ]] && rounds=20000
clang -O2 -w -Iinclude -Itests/c -Ibench/rust tests/c/interop.c "$OUT/q.o" out/rust/libquicrust.a $RL -o "$OUT/interop"; "$OUT/interop" $CERT $rounds
clang $SAN -Iinclude -Itests/c -Ibench/rust tests/c/interop.c "$OUT/q.san.o" out/rust/libquicrust.a $RL -o "$OUT/interop-san"; "$OUT/interop-san" $CERT 400

step "fuzzing under ASan/UBSan, then the same cases in the wasm module"
clang $SAN -Iinclude -Itests/c tests/c/fuzz.c "$OUT/q.san.o" -o "$OUT/fuzz-san"
clang -O2 -w -Iinclude -Itests/c tests/c/fuzz.c "$OUT/q.o" -o "$OUT/fuzz"
if [[ $full == 1 ]]; then seeds=(101 102 103); n=200000; wn=30000; else seeds=(101); n=200000; wn=12000; fi
for s in "${seeds[@]}"; do "$OUT/fuzz-san" -n $n -s "$s"; done
"$OUT/fuzz" -n $wn -s 201 -d "$OUT/cases.bin" > /dev/null
node tests/wasm/wasm.mjs "$OUT/dist/clever_quic.wasm" tests/vectors/rfc9001.txt "$OUT/cases.bin"

if [[ $full == 1 ]]; then
  step "mutation tests"
  tests/mutants.sh > "$OUT/mutants.log" || { cat "$OUT/mutants.log"; fail "a planted bug survived"; }
  echo "   $(grep -c '^KILLED' "$OUT/mutants.log") planted bugs, all caught"
fi
echo "== all passed"
