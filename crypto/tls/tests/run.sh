#!/usr/bin/env bash
# The gate: everything that must hold before a commit (README.md, "Tests").
#
#   tests/run.sh            the fast tier (a few minutes once proofs are cached)
#   tests/run.sh --full     300,000 fuzz cases under ASan/UBSan, 100,000 replayed in each wasm
#
#  1. obligations: `clever check`; `clever prove` of every module with laws (all proven,
#     cached in out/prove-cache) and of the API (the @noabort obligations exactly as
#     tests/noabort.expect); `--require-noabort` for C, `clever wasm --direct` and the
#     LLVM route; the emitted C holds no trap instruction, and no trap check is reachable
#     from an export in either wasm module (tools/wasm_traps.py); tools/sites.py finds no
#     trap site in the package's own code on either target
#  2. secrets: every `declassify` is one tests/declassify.expect lists
#  3. vectors (tests/c/vectors.c): SHA-2, HMAC (RFC 4231), HKDF (RFC 5869), every key
#     schedule step of RFC 8448's two handshakes, and both handshakes through the engine's
#     own transcript and key schedule code, byte for byte
#  4. primitives (tests/c/crypto.c) against RFC 8439/8032 and OpenSSL's libcrypto
#  5. the engine against itself (tests/c/loop.c), -O2 and ASan/UBSan, and with -DCLEVER_NO_HW
#     (AES-GCM on its reference body: both sides must pick ChaCha20-Poly1305)
#  6. memory BIO and pipe interop (tests/sessions.sh), optional TCP (TLS_TCP=1) with OpenSSL 4.1.0 and rustls, both directions
#  7. fuzzing (tests/c/fuzz.c under ASan/UBSan; cases from a -DCLEVER_NO_HW build replayed in
#     both wasm modules, tests/wasm/fuzz.mjs)
#  8. dist/ is what tools/dist.sh makes of the sources now; tests/unit/clever.lock is current
#
# Needs clang, node, python3, cargo (offline, for rustls), wasm2wat (wabt) and OpenSSL 4.1.0
# (Homebrew openssl@4). Heavy steps take the host lock (tools/heavy.sh). CLEVER_TV=strict.
# Expected outputs never come from the code under test: published vectors, OpenSSL,
# rustls, crypto's ML-KEM, and the run's own peer.
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
C=tools/clever.sh
OUT=out/test
mkdir -p "$OUT"
full=0; [[ ${1:-} == --full ]] && full=1
fail() { echo "FAIL: $*"; exit 1; }
step() { echo "== $*"; }
# Independent parts of a step run at the same time: `par NAME CMD...` starts one (output to
# its own log), `join` waits for all of them, prints their logs in order and fails if any
# failed. At most JOBS (default 4) run at once.
JOBS=${JOBS:-4}
par_names=(); par_pids=()
par() {
  local name=$1; shift
  while (( $(jobs -rp | wc -l) >= JOBS )); do sleep 0.1; done
  ( set -e; "$@" ) > "$OUT/par.$name.log" 2>&1 &
  par_names+=("$name"); par_pids+=($!)
}
join() {
  local i bad=""
  for i in "${!par_pids[@]}"; do
    wait "${par_pids[$i]}" || bad+=" ${par_names[$i]}"
    cat "$OUT/par.${par_names[$i]}.log"
  done
  par_names=(); par_pids=()
  [[ -z $bad ]] || fail "in:$bad"
}
OSSL_PREFIX=${OSSL_PREFIX:-/opt/homebrew/opt/openssl@4}
OPENSSL=${OPENSSL:-/opt/homebrew/bin/openssl}
[[ -f $OSSL_PREFIX/include/openssl/ssl.h ]] || fail "OpenSSL 4 headers not found (brew install openssl@4)"
$OPENSSL version | grep -q '^OpenSSL 4\.1\.0' || fail "OpenSSL 4.1.0 is needed at $OPENSSL"

[[ ${1:-} == __prove ]] || step "obligations"
$C check src/api.clvr > /dev/null
prove_module() { # FILE: every law proven (each run under tools/prove.sh's memory ceiling)
  local f=$1 log; log=$OUT/prove.$(basename "$1" .clvr).log
  tools/prove.sh "$f" "$OUT/$(basename "$f" .clvr).proofs.json" > "$log" 2>&1 || { cat "$log"; fail "clever prove $f"; }
  if [[ $f == src/api.clvr ]]; then
    grep '^noabort' "$log" | sed -E 's/ +/ /g' | diff -u tests/noabort.expect - || fail "the @noabort obligations differ from tests/noabort.expect"
    return
  fi
  if grep -Eq '^(FAILED|failed|unproven)' "$log"; then cat "$log"; fail "a law of $f is not proven"; fi
  # not vacuous: the solver's own answer decides where 100 random inputs did not meet the guard
  local vac=$OUT/$(basename "$f").vacuity.log law
  $C laws "$f" --vacuity -n 100 --seed 1 > "$vac" || true
  grep -q '^bv ok law\|^ok law' "$vac" || { cat "$vac"; fail "vacuity of $f"; }
  for law in $(sed -nE 's/^VACUOUS law ([a-z0-9_]+):.*/\1/p' "$vac"); do
    grep -q "^bv ok law $law:" "$vac" || { cat "$vac"; fail "law $law of $f is vacuous"; }
  done
  echo "   $f: $(grep -c '^proven' "$log") laws proven"
}
prove_all() { # one host lock for the group, its members side by side
  local f
  for f in $(grep -l '^law' $(find src -name '*.clvr' | sort)) src/api.clvr; do par "prove-$(basename "$f" .clvr)" prove_module "$f"; done
  join
}
if [[ ${1:-} == __prove ]]; then prove_all; exit 0; fi
tools/heavy.sh "$0" __prove
emit() { # NAME ARGS...: clever ARGS, quiet unless it fails
  local n=$1; shift
  $C $(printf '%s\n' "$@") > "$OUT/noabort.$n.log" 2>&1 || { cat "$OUT/noabort.$n.log"; fail "--require-noabort ($n)"; }
}
# the wasm modules and dist/ take longest and only the last tests need them: they are made
# beside the native tests (wasm_part), and waited for before "dist/ is current"
wasm_part() {
  emit $1 wasm src/api.clvr $2 --require-noabort -o "$OUT/tls13.$1.wasm"
  python3 -I tools/wasm_traps.py "$OUT/tls13.$1.wasm" > "$OUT/traps.$1.log" || { cat "$OUT/traps.$1.log"; fail "a trap check is reachable in the $1 wasm"; }
}
bg_names=(); bg_pids=()
bg() { ( set -e; "${@:2}" ) > "$OUT/bg.$1.log" 2>&1 & bg_names+=("$1"); bg_pids+=($!); }   # (counts towards JOBS)
bg_wait() { # NAME: its log, or a failure
  local i
  for i in "${!bg_names[@]}"; do
    [[ ${bg_names[$i]} == "$1" ]] || continue
    wait "${bg_pids[$i]}" || { cat "$OUT/bg.$1.log"; fail "$1"; }
    cat "$OUT/bg.$1.log"
  done
}
trap 'kill "${bg_pids[@]}" 2>/dev/null || true' EXIT
rm -f "$OUT"/tls13.{c,h,direct.wasm,llvm.wasm} "$OUT"/dist/*
bg direct wasm_part direct --direct
bg llvm wasm_part llvm ""
bg dist tools/dist.sh "$OUT/dist"
par c emit c c src/api.clvr --require-noabort -o "$OUT/tls13.c"
par header $C header src/api.clvr -o "$OUT/tls13.h"
par unit emit unit c tests/unit/unit.clvr --require-noabort -o "$OUT/unit.c"
par unit-h $C header tests/unit/unit.clvr -o "$OUT/unit.h"
join > /dev/null
traps=$(grep -v '^ \*' "$OUT/tls13.c" | grep -c '__builtin_trap' || true)
[[ $traps == 0 ]] || fail "the emitted C holds $traps trap instruction(s)"
no_sites() {
  local sites
  sites=$(python3 -I tools/sites.py src/api.clvr --target $1 2>&1 | grep -c '^src/' || true)
  [[ $sites == 0 ]] || { python3 -I tools/sites.py src/api.clvr --target $1 | grep '^src/'; fail "trap sites in the package ($1)"; }
}
for t in c wasm; do par "sites-$t" no_sites $t; done
join
echo "   $(wc -l < tests/noabort.expect | tr -d " ") exports @noabort(strict); no trap instruction in the C"

step "secrets"
python3 -I tools/declassify.py src | diff -u tests/declassify.expect - || fail "the declassifications differ from tests/declassify.expect"
$C secrets src/api.clvr > "$OUT/secrets.log" 2>&1 || { cat "$OUT/secrets.log"; fail "clever secrets"; }
echo "   $(wc -l < tests/declassify.expect | tr -d ' ') functions declassify, each listed and reviewed"

step "tests, each built and run beside the others: RFC 8448 and hash vectors; primitives against
   OpenSSL's libcrypto; the engine against itself (-O2, ASan/UBSan, -DCLEVER_NO_HW); interop with
   OpenSSL 4.1.0 and rustls; fuzzing under ASan/UBSan, and the same cases in both wasm modules"
if [[ $full == 1 ]]; then seeds=(101 102 103); fuzz_n=100000; wasm_n=100000; else seeds=(101); fuzz_n=30000; wasm_n=3000; fi
I="-w -I $OUT -I tests/c"
quiet() { local log=$OUT/$1.log; shift; "$@" > "$log" 2>&1 || { tail -40 "$log"; exit 1; }; tail -1 "$log"; }
# (each generated C file is compiled once per configuration and linked where it is needed)
asan() {
  local san="-O1 -gline-tables-only -fsanitize=address,undefined -fno-sanitize-recover=all"
  # (line tables only: full variable locations took 70% of a two-minute compile)
  clang $san $I -c "$OUT/tls13.c" -o "$OUT/tls13-asan.o"
  clang $san $I tests/c/loop.c "$OUT/tls13-asan.o" -o "$OUT/loop-asan"
  clang $san $I tests/c/fuzz.c "$OUT/tls13-asan.o" -o "$OUT/fuzz-asan"
  quiet loop-asan "$OUT/loop-asan" tests/certs
  local s
  for s in "${seeds[@]}"; do quiet "fuzz-$s" "$OUT/fuzz-asan" -n $fuzz_n -s $s tests/certs
    grep -q "^fuzz: $fuzz_n cases (seed $s), 0 failures" "$OUT/fuzz-$s.log" || fail "fuzz seed $s did not run $fuzz_n cases"
  done
}
unit() { # NAME FLAGS...: the primitives (and the vectors) in one configuration
  local t=$1; shift
  clang -O2 "$@" $I -c "$OUT/unit.c" -o "$OUT/$t.o"
  clang -O2 $I tests/c/vectors.c "$OUT/$t.o" -o "$OUT/vectors-$t"
  clang -O2 $I -I "$OSSL_PREFIX/include" tests/c/crypto.c "$OUT/$t.o" -L"$OSSL_PREFIX/lib" -lcrypto \
    -Wl,-rpath,"$OSSL_PREFIX/lib" -o "$OUT/crypto-$t"
  quiet "vectors-$t" "$OUT/vectors-$t" tests/vectors/rfc8448-simple.txt tests/vectors/rfc8448-hrr.txt
  quiet "crypto-$t" "$OUT/crypto-$t" -n $((full ? 4 : 1))
}
native() {
  clang -O2 $I -c "$OUT/tls13.c" -o "$OUT/tls13.o"
  clang -O2 $I tests/c/loop.c "$OUT/tls13.o" -o "$OUT/loop"
  clang -O2 $I tools/tls_cli.c "$OUT/tls13.o" -o "$OUT/tls_cli"
  quiet loop "$OUT/loop" tests/certs
  # no piece of a key is left on the stack below any call
  clang -O2 $I tests/c/stack_scan.c "$OUT/tls13.o" -o "$OUT/stack-scan"
  quiet stack-scan "$OUT/stack-scan" tests/certs
}
# AES-GCM on its reference body (as on wasm, or a build without the CPU flags): both sides
# prefer ChaCha20-Poly1305 (loop.c checks the suite of every handshake). The wasm modules run
# that body too (aesHardware() is false), so their cases come from this build: the same suite
# choice, the same bytes
nohw() {
  clang -O2 -DCLEVER_NO_HW $I -c "$OUT/tls13.c" -o "$OUT/tls13-nohw.o"
  clang -O2 -DCLEVER_NO_HW $I tests/c/loop.c "$OUT/tls13-nohw.o" -o "$OUT/loop-nohw"
  clang -O2 -DCLEVER_NO_HW $I tools/tls_cli.c "$OUT/tls13-nohw.o" -o "$OUT/tls_cli-nohw"
  clang -O2 -DCLEVER_NO_HW $I tests/c/fuzz.c "$OUT/tls13-nohw.o" -o "$OUT/fuzz-nohw"
  quiet loop-nohw "$OUT/loop-nohw" tests/certs
  quiet fuzz-nohw "$OUT/fuzz-nohw" -d $wasm_n -s 201 tests/certs "$OUT/wcases.bin"
}
interop() { # I/N
  local log=$OUT/interop.${1%/*}.log
  SHARD=$1 OPENSSL=$OPENSSL tests/interop.sh "$OUT/tls_cli" out/rust/rustls_peer "$OUT/tls_cli-nohw" > "$log" 2>&1 \
    || { cat "$log"; fail "interop"; }
}
SANITIZE=$full tools/heavy.sh tests/sessions.sh "$OUT"
tools/heavy.sh bench/rust/build.sh out/rust > "$OUT/rust.log" 2>&1 || { cat "$OUT/rust.log"; fail "the rustls peer"; }
bg asan asan
par unit unit unit
par unit-nohw unit unit-nohw -DCLEVER_NO_HW
par native native
par nohw nohw
join
for i in 0 1 2; do par "interop-$i" interop $i/3; done
join
# the shards ran every check once
grep -h '^== interop:' "$OUT"/interop.[012].log | awk '{p+=$3; f+=$5; n=$8} END {print "== interop: " p " passed, " f " failed, of " n; exit !(f == 0 && p == n)}' \
  || fail "interop: the shards did not run every check"
bg_wait asan
bg_wait direct; bg_wait llvm
echo "   no trap check reachable in either wasm module"
node tests/wasm/fuzz.mjs tests/certs "$OUT/wcases.bin" "$OUT/tls13.direct.wasm" "$OUT/tls13.llvm.wasm"
node tests/wasm/sessions.mjs "$OUT/tls13.direct.wasm" "$OUT/tls13.llvm.wasm"

step "dist/ and clever.lock are current"
bg_wait dist > /dev/null
for f in clever_tls13.c clever_tls13.h clever_tls13.wasm; do
  cmp -s "$OUT/dist/$f" "dist/$f" || fail "dist/$f differs from what the sources and this compiler give: run tools/dist.sh"
done
if ! $C lock tests/unit > "$OUT/lock.log" 2>&1; then
  grep -qv '^toolchain:' "$OUT/lock.log" && { cat "$OUT/lock.log"; fail "clever.lock differs: review, then clever lock tests/unit --accept"; }
  echo "   note: the compiler differs from the one clever.lock was accepted with"
fi
echo "   dist/ regenerates byte for byte; tests/unit/clever.lock is current"
echo "== all passed"
