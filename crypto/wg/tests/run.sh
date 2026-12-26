#!/usr/bin/env bash
# The gate: everything that must hold before a commit.
#
#   tests/run.sh            the fast tier
#   tests/run.sh --full     + the million X25519 iterations, 300,000 fuzz cases under
#                             ASan/UBSan, 200 interop rounds, the mutation tests
#
#  1. obligations: no `unsafe` in src/; `clever check`; every law of src/laws.clvr proven, none
#     unproven; the @noabort obligations exactly as tests/noabort.expect; `--require-noabort`
#     for C and both wasm routes under strict translation validation; no trap site in the
#     package on either target (tools/sites.py)
#  2. tools/dist.sh: include/ regenerates byte for byte; no trap or abort token in clever_wg.c outside comments;
#     no `unreachable`, no import in clever_wg.wasm; no trap check reachable from an export in
#     the direct emitter's module (tools/wasm_traps.py)
#  3. secrets: every `declassify` is one tests/declassify.expect lists
#  4. vectors: tests/vectors/vectors.txt, -O2 and ASan/UBSan
#  5. the engine against itself and reference models, -O2 and ASan/UBSan
#  6. live interop with BoringTun 0.7.1 (Rust), -O2 and ASan/UBSan on our side
#  7. fuzzing under ASan/UBSan; the same cases in both wasm modules
#
# Needs clang, node, python3, wasm2wat (wabt) and cargo. Expected outputs never come from the
# code under test: published vectors, BoringTun, Node's X25519, reference models.
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
C=tools/clever.sh
OUT=out/test
mkdir -p "$OUT"
full=0; [[ ${1:-} == --full ]] && full=1
fail() { echo "FAIL: $*"; exit 1; }
step() { echo "== $*"; }
SAN="-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -w"
RFW="-framework Security -framework CoreFoundation"

step "obligations"
if awk '{ sub(/\/\/.*/, ""); if (/(^|[^A-Za-z_])unsafe([^A-Za-z_]|$)/) { print FILENAME ":" FNR ": " $0; f = 1 } } END { exit !f }' src/*.clvr; then fail "unsafe in src/"; fi
$C check src/api.clvr > /dev/null
tools/heavy.sh tools/prove.sh src/laws.clvr "$OUT/laws.proofs.json" > "$OUT/prove.log" 2>&1 || { cat "$OUT/prove.log"; fail "clever prove src/laws.clvr"; }
grep -Eq '^(FAILED|failed|unproven|assumed|tested)' "$OUT/prove.log" && { cat "$OUT/prove.log"; fail "a law is not proven"; }
laws=$(grep -c '^law ' src/laws.clvr); kern=$(grep -c '^proven (clever kernel)' "$OUT/prove.log"); lean=$(grep '^proven ' "$OUT/prove.log" | grep -vc 'clever kernel' || true)
[[ $((kern + lean)) == "$laws" ]] || fail "$laws laws, $((kern + lean)) proven"
echo "   $laws laws proven: $kern by Clever's kernel, $lean by Lean's"
$C c src/api.clvr --require-noabort -o "$OUT/wg.c" > "$OUT/noabort.log" 2>&1 || { grep -v proven "$OUT/noabort.log"; fail "--require-noabort (C)"; }
$C prove src/api.clvr -o "$OUT/api.json" > "$OUT/api.log" 2>&1 || { cat "$OUT/api.log"; fail "clever prove src/api.clvr"; }
grep '^noabort' "$OUT/api.log" | sed -E 's/ +/ /g' | diff -u tests/noabort.expect - || fail "the @noabort obligations differ from tests/noabort.expect"
for target in c wasm; do
  s=$(python3 -I tools/sites.py src/api.clvr --target $target 2>&1); [[ $s == "no trap sites" ]] || { echo "$s"; fail "trap sites ($target)"; }
done
echo "   $(wc -l < tests/noabort.expect | tr -d ' ') exports @noabort(strict): proven; 0 trap sites (C and wasm); 0 unsafe"

step "generated code and include/"
tools/dist.sh "$OUT/dist" > "$OUT/dist.log" 2>&1 || { cat "$OUT/dist.log"; fail "tools/dist.sh"; }
cmp -s "$OUT/dist/clever_wg.h" include/clever_wg.h || fail "include/clever_wg.h differs from what the sources and this compiler give: run tools/dist.sh"
# comments and strings stripped, then every trap or heap token (the tool checks itself first)
tokens=$(python3 -I tools/c_tokens.py "$OUT/dist/clever_wg.c") || fail "trap tokens in $OUT/dist/clever_wg.c: $tokens"
read -r traps heap <<< "$tokens"
[[ $traps == 0 && $heap == 0 ]] || fail "$OUT/dist/clever_wg.c holds $traps trap and $heap heap tokens"
# the compiled object: no brk instruction, and nothing undefined but memory primitives
clang -O2 -fno-stack-protector -w -c "$OUT/dist/clever_wg.c" -o "$OUT/wg.nsp.o"
otool -tv "$OUT/wg.nsp.o" > "$OUT/wg.asm"
[[ $(grep -cw ret "$OUT/wg.asm") -gt 32 ]] || fail "the disassembly is empty"
brk=$(grep -cwE 'brk|udf' "$OUT/wg.asm" || true)
[[ $brk == 0 ]] || fail "$brk trap instructions in the object"
# (memset_s and one thread-local mark: the compiler's erasure of secret stack, clever 0.4 on)
undef=$(nm -u "$OUT/wg.nsp.o" | grep -vwE '_memcpy|_memset|_memset_s|_bzero|_memmove|___chkstk_darwin|__tlv_bootstrap' || true)
[[ -z $undef ]] || fail "undefined symbols: $undef"
wat=$(wasm2wat "$OUT/dist/clever_wg.wasm")
[[ $(grep -c '(export "wg_' <<< "$wat") == 32 ]] || fail "clever_wg.wasm does not have 32 wg_ exports"
un=$(grep -c unreachable <<< "$wat" || true); im=$(grep -c '(import' <<< "$wat" || true)
[[ $un == 0 && $im == 0 ]] || fail "$OUT/dist/clever_wg.wasm: $un unreachable, $im imports"
$C wasm src/api.clvr --direct --require-noabort -o "$OUT/wg.direct.wasm" > "$OUT/direct.log" 2>&1 || { cat "$OUT/direct.log"; fail "wasm --direct"; }
python3 -I tools/wasm_traps.py "$OUT/wg.direct.wasm" > "$OUT/traps.log" || { cat "$OUT/traps.log"; fail "a trap check is reachable in the direct module"; }
echo "   current; clever_wg.c: $traps trap tokens, $heap heap tokens, $brk trap instructions in its object; clever_wg.wasm: $un unreachable, $im imports; direct module: 0 reachable trap checks"

step "secrets"
python3 -I tools/declassify.py src | diff -u tests/declassify.expect - || fail "the declassifications differ from tests/declassify.expect"
$C secrets src/api.clvr > "$OUT/secrets.log" 2>&1 || { cat "$OUT/secrets.log"; fail "clever secrets"; }
echo "   $(wc -l < tests/declassify.expect | tr -d ' ') functions declassify, each listed"

clang -O2 -w -c "$OUT/dist/clever_wg.c" -o "$OUT/wg.o"
clang $SAN -c "$OUT/dist/clever_wg.c" -o "$OUT/wg.san.o"

step "vectors"
clang -O2 -w -Iinclude tests/c/vectors.c "$OUT/wg.o" -o "$OUT/vectors"
"$OUT/vectors" tests/vectors/vectors.txt $([[ $full == 1 ]] && echo -full) | tail -1
clang $SAN -Iinclude tests/c/vectors.c "$OUT/wg.san.o" -o "$OUT/vectors-san"
"$OUT/vectors-san" tests/vectors/vectors.txt | tail -1

step "the engine against itself"
clang -O2 -w -Iinclude -Itests/c tests/c/loop.c "$OUT/wg.o" -o "$OUT/loop"; "$OUT/loop"
clang $SAN -Iinclude -Itests/c tests/c/loop.c "$OUT/wg.san.o" -o "$OUT/loop-san"; "$OUT/loop-san"

tests/pair.sh "$OUT/dist" "$OUT/pair" -O2; tests/pair.sh "$OUT/dist" "$OUT/pair-san" $SAN

step "interop with BoringTun"
tools/heavy.sh bench/rust/build.sh out/rust > "$OUT/rust.log" 2>&1 || { tail -20 "$OUT/rust.log"; fail "cargo build"; }
rounds=40; [[ $full == 1 ]] && rounds=200
clang -O2 -w -Iinclude -Itests/c -Ibench/rust tests/c/interop.c "$OUT/wg.o" out/rust/libwgrust.a $RFW -o "$OUT/interop"; "$OUT/interop" $rounds
clang $SAN -Iinclude -Itests/c -Ibench/rust tests/c/interop.c "$OUT/wg.san.o" out/rust/libwgrust.a $RFW -o "$OUT/interop-san"; "$OUT/interop-san" 10

step "fuzzing under ASan/UBSan, then the same cases in both wasm modules"
clang $SAN -Iinclude -Itests/c tests/c/fuzz.c "$OUT/wg.san.o" -o "$OUT/fuzz-san"
clang -O2 -w -Iinclude -Itests/c tests/c/fuzz.c "$OUT/wg.o" -o "$OUT/fuzz"
if [[ $full == 1 ]]; then seeds=(101 102 103); n=100000; wn=20000; else seeds=(101); n=100000; wn=3000; fi
for s in "${seeds[@]}"; do "$OUT/fuzz-san" -n $n -s "$s"; done
"$OUT/fuzz" -n $wn -s 201 -d "$OUT/cases.bin" > /dev/null
node tests/wasm/wasm.mjs "$OUT/dist/clever_wg.wasm" tests/vectors/vectors.txt "$OUT/cases.bin"
node tests/wasm/wasm.mjs "$OUT/wg.direct.wasm" tests/vectors/vectors.txt "$OUT/cases.bin"

if [[ $full == 1 ]]; then
  step "mutation tests"
  tests/mutants.sh > "$OUT/mutants.log" || { cat "$OUT/mutants.log"; fail "a planted bug survived"; }
  echo "   $(grep -c '^KILLED' "$OUT/mutants.log") planted bugs, all caught"
fi
echo "== all passed"
