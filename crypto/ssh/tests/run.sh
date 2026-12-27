#!/usr/bin/env bash
# The gate: everything that must hold before a commit.
#
#   tests/run.sh            the fast tier
#   tests/run.sh --full     + 1,000,000 fuzz cases under ASan/UBSan, the planted bugs, more replays
#
#  1. obligations: no `unsafe` in src/; `clever check`; every law proven by Clever's kernel; the
#     @noabort obligations exactly as tests/noabort.expect; `--require-noabort` for C and both wasm
#     routes under strict translation validation; no trap site in the package (tools/sites.py)
#  2. tools/dist.sh: include/ regenerates byte for byte; no trap or heap token in clever_ssh.c outside comments, no
#     trap instruction in its object; 0 imports and 0 `unreachable` in clever_ssh.wasm; no trap check
#     reachable from an export in the direct emitter's module (tools/wasm_traps.py)
#  3. secrets: every `declassify` is one tests/declassify.expect lists
#  4. vectors: tests/vectors (OpenSSH 10.6p2's code, RFCs, FIPS, NIST ACVP), -O2 with the AES and
#     PMULL instructions, ASan/UBSan, and -DCLEVER_NO_HW (the intrinsics' constant-time reference bodies)
#  5. the engine against itself and reference models, -O2 and ASan/UBSan
#  6. live interop with OpenSSH and russh, and Terrapin attacks between real peers (ASan/UBSan on our side)
#  7. fuzzing under ASan/UBSan; vectors, a session and the fuzz packets in both wasm modules
#
# Needs clang, node, python3, wabt, cargo, OpenSSH's ssh, sshd and ssh-keygen. Expected outputs never
# come from the code under test.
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
V="tests/vectors/openssh.txt tests/vectors/published.txt"

step "obligations"
if awk '{ sub(/\/\/.*/, ""); if (/(^|[^A-Za-z_])unsafe([^A-Za-z_]|$)/) { print FILENAME ":" FNR ": " $0; f = 1 } } END { exit !f }' src/*.clvr; then fail "unsafe in src/"; fi
$C check src/api.clvr > /dev/null
laws=0
for f in $(grep -l '^law ' src/*.clvr); do
  tools/heavy.sh tools/prove.sh "$f" "$OUT/$(basename "$f").json" > "$OUT/prove.log" 2>&1 || { cat "$OUT/prove.log"; fail "clever prove $f"; }
  n=$(grep -c '^law ' "$f"); k=$(grep -c '^proven (clever kernel)' "$OUT/prove.log" || true)
  [[ $n == "$k" ]] || { cat "$OUT/prove.log"; fail "$f: $n laws, $k proven by the kernel"; }
  laws=$((laws + n))
done
echo "   $laws laws, all proven by Clever's kernel"
$C c src/api.clvr --require-noabort -o "$OUT/ssh.c" > "$OUT/noabort.log" 2>&1 || { grep -v proven "$OUT/noabort.log"; fail "--require-noabort (C)"; }
$C prove src/api.clvr -o "$OUT/api.json" > "$OUT/api.log" 2>&1 || { cat "$OUT/api.log"; fail "clever prove src/api.clvr"; }
grep '^noabort' "$OUT/api.log" | sed -E 's/ +/ /g' | diff -u tests/noabort.expect - || fail "the @noabort obligations differ from tests/noabort.expect"
for target in c wasm; do
  s=$(python3 -I tools/sites.py src/api.clvr --target $target 2>&1); [[ $s == "no trap sites" ]] || { echo "$s"; fail "trap sites ($target)"; }
done
exports=$(wc -l < tests/noabort.expect | tr -d ' ')
[[ $(grep -c '^export fun' src/api.clvr) == "$exports" && $(grep -c '^@noabort(strict)' src/api.clvr) == "$exports" ]] || fail "an export without @noabort(strict)"
echo "   $exports exports @noabort(strict): proven; 0 trap sites (C and wasm); 0 unsafe"

step "generated code and include/"
tools/dist.sh "$OUT/dist" > "$OUT/dist.log" 2>&1 || { cat "$OUT/dist.log"; fail "tools/dist.sh"; }
cmp -s "$OUT/dist/clever_ssh.h" include/clever_ssh.h || fail "include/clever_ssh.h differs from what the sources and this compiler give: run tools/dist.sh"
tokens=$(python3 -I tools/c_tokens.py "$OUT/dist/clever_ssh.c") || fail "trap tokens in $OUT/dist/clever_ssh.c: $tokens"
read -r traps heap <<< "$tokens"
[[ $traps == 0 && $heap == 0 ]] || fail "$OUT/dist/clever_ssh.c holds $traps trap and $heap heap tokens"
clang -O2 -fno-stack-protector -w -c "$OUT/dist/clever_ssh.c" -o "$OUT/ssh.nsp.o"
otool -tv "$OUT/ssh.nsp.o" > "$OUT/ssh.asm"
[[ $(grep -cw ret "$OUT/ssh.asm") -ge $exports ]] || fail "the disassembly is empty"
brk=$(grep -cwE 'brk|udf' "$OUT/ssh.asm" || true)
[[ $brk == 0 ]] || fail "$brk trap instructions in the object"
undef=$(nm -u "$OUT/ssh.nsp.o" | grep -vwE '_memcpy|_memset|_memset_pattern16|_bzero|_memmove|___chkstk_darwin' || true)
[[ -z $undef ]] || fail "undefined symbols: $undef"
wasm2wat "$OUT/dist/clever_ssh.wasm" > "$OUT/ssh.wat"
[[ $(grep -c '(export "ssh_' "$OUT/ssh.wat") == "$exports" ]] || fail "clever_ssh.wasm does not have $exports ssh_ exports"
un=$(grep -c unreachable "$OUT/ssh.wat" || true); im=$(grep -c '(import' "$OUT/ssh.wat" || true)
[[ $un == 0 && $im == 0 ]] || fail "$OUT/dist/clever_ssh.wasm: $un unreachable, $im imports"
$C wasm src/api.clvr --direct --require-noabort -o "$OUT/ssh.direct.wasm" > "$OUT/direct.log" 2>&1 || { cat "$OUT/direct.log"; fail "wasm --direct"; }
python3 -I tools/wasm_traps.py "$OUT/ssh.direct.wasm" > "$OUT/traps.log" || { cat "$OUT/traps.log"; fail "a trap check is reachable in the direct module"; }
echo "   current; clever_ssh.c: $traps trap tokens, $heap heap tokens, $brk trap instructions in its object; clever_ssh.wasm: $un unreachable, $im imports; direct module: 0 reachable trap checks"

step "secrets"
python3 -I tools/declassify.py src | diff -u tests/declassify.expect - || fail "the declassifications differ from tests/declassify.expect"
$C secrets src/api.clvr > "$OUT/secrets.log" 2>&1 || { cat "$OUT/secrets.log"; fail "clever secrets"; }
echo "   $(grep -vc '^laws.clvr' tests/declassify.expect) functions of the engine declassify, each listed"

clang -O2 -w -c "$OUT/dist/clever_ssh.c" -o "$OUT/ssh.o"
clang $SAN -c "$OUT/dist/clever_ssh.c" -o "$OUT/ssh.san.o"
clang -O2 -w -DCLEVER_NO_HW -c "$OUT/dist/clever_ssh.c" -o "$OUT/ssh.nohw.o"
aese=$(otool -tv "$OUT/ssh.o" | grep -cw aese || true); pmull=$(otool -tv "$OUT/ssh.o" | grep -cwE 'pmull2?' || true)
nohw=$(otool -tv "$OUT/ssh.nohw.o" | grep -cwE 'aese|pmull2?' || true)
[[ $aese -gt 0 && $pmull -gt 0 && $nohw == 0 ]] || fail "AES/PMULL instructions: $aese aese, $pmull pmull; $nohw in the CLEVER_NO_HW build"
clang -O2 -w -Iinclude -Itests/c tests/c/vectors.c "$OUT/ssh.nohw.o" -o "$OUT/vectors-nohw"
for t in vectors loop fuzz peer; do
  clang -O2 -w -Iinclude -Itests/c tests/c/$t.c "$OUT/ssh.o" -o "$OUT/$t"
  clang $SAN -Iinclude -Itests/c tests/c/$t.c "$OUT/ssh.san.o" -o "$OUT/$t-san"
done

step "vectors: -O2 (AES and PMULL instructions), ASan/UBSan, -DCLEVER_NO_HW (the reference bodies)"
"$OUT/vectors" $V; "$OUT/vectors-san" $V; "$OUT/vectors-nohw" $V
step "the engine against itself, -O2 and ASan/UBSan"
"$OUT/loop"; "$OUT/loop-san"

step "live interop"
tools/heavy.sh bench/rust/build.sh out/rust > "$OUT/rust.log" 2>&1 || { tail -20 "$OUT/rust.log"; fail "cargo build"; }
tests/interop.sh "$OUT/peer-san" out/rust/russh_peer

step "fuzzing under ASan/UBSan; both wasm modules"
if [[ $full == 1 ]]; then seeds=(101 102 103 104 105 106 107 108 109 110); wn=20000; else seeds=(101 102); wn=4000; fi
for s in "${seeds[@]}"; do "$OUT/fuzz-san" -n 100000 -s "$s"; done
"$OUT/fuzz" -n $wn -s 201 -d "$OUT/cases.bin" > /dev/null
for m in "$OUT/dist/clever_ssh.wasm" "$OUT/ssh.direct.wasm"; do node tests/wasm/wasm.mjs "$m" $V --cases "$OUT/cases.bin"; done

if [[ $full == 1 ]]; then
  step "planted bugs"
  tests/mutants.sh > "$OUT/mutants.log" || { cat "$OUT/mutants.log"; fail "a planted bug survived"; }
  echo "   $(grep -c '^KILLED' "$OUT/mutants.log") planted bugs, all caught"
  step "bugs planted in the functions the laws speak about"
  tests/lawmutants.sh > "$OUT/lawmutants.log" || { grep -v REFUTED "$OUT/lawmutants.log"; fail "the laws missed a bug"; }
  echo "   $(grep -c '^REFUTED' "$OUT/lawmutants.log") bugs, all refuted by the prover"
fi
echo "== all passed"
