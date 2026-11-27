#!/usr/bin/env bash
# The gate: everything that must hold before a commit (README.md, "Tests").
#
#   tests/run.sh            the fast tier
#   tests/run.sh --full     more fuzz cases (200,000 under ASan/UBSan and in the differential)
#
#  1. obligations: `clever check`; `clever prove` of every module with laws (all proven:
#     no `sorry`, no unproven law) and of the API (the @noabort obligations exactly as
#     tests/noabort.expect); `--require-noabort` for C, `clever wasm --direct` and the LLVM
#     route; no trap instruction in the emitted C; no trap check reachable from an export in
#     either wasm module (tools/wasm_traps.py); tools/sites.py finds no trap site in src/
#  2. signatures: Wycheproof (RSA PKCS#1/PSS, ECDSA P-256/P-384, Ed25519) and random
#     signatures from OpenSSL's libcrypto (RSA 2048..8192, ECDSA, Ed25519)
#  3. x509-limbo: every scored case as limbo expects except tests/limbo/expect.txt's, the
#     same answers under ASan/UBSan, and in both wasm modules
#  4. fuzzing: generated and re-signed chains (tests/fuzz/gen.c) under ASan/UBSan, the same
#     answers as -O2, and in both wasm modules; a million (--full: three) byte-level
#     mutations of the fixture chains (tests/c/rawfuzz.c): no damaged chain accepted,
#     parse offsets inside the input, deterministic answers
#  5. differential: limbo and the fuzz cases through OpenSSL 4.1.0, rustls-webpki and Go
#     crypto/x509 (tests/diff); fails if clever-x509 accepts a path all three reject that
#     tests/diff/accept-alone.txt does not list
#  6. dist/ is what tools/dist.sh makes of the sources now
#
# Needs clang, node, python3, go, cargo (offline), wasm2wat and OpenSSL 4.1.0 (Homebrew
# openssl@4); the suites in out/suites (tests/suites/fetch.sh). Heavy steps take the host
# lock (tools/heavy.sh: the proofs and the Rust build; the rest is single-threaded and
# short). CLEVER_TV=strict.
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
C=tools/clever.sh
OUT=out/test
mkdir -p "$OUT"
full=0; [[ ${1:-} == --full ]] && full=1
fail() { echo "FAIL: $*"; exit 1; }
step() { echo "== $*"; }
O=${OSSL_PREFIX:-/opt/homebrew/opt/openssl@4}
[[ -f $O/include/openssl/x509.h ]] || fail "OpenSSL 4 headers not found (brew install openssl@4)"
[[ -f out/suites/x509-limbo/limbo.json && -d out/suites/wycheproof ]] || fail "suites missing: tests/suites/fetch.sh"

step "obligations"
$C check src/api.clvr > /dev/null
tools/heavy.sh tools/prove-all.sh > "$OUT/prove-all.log" 2>&1 || { cat "$OUT/prove-all.log"; fail "clever prove (see out/test/prove-*.log)"; }
grep -v '^heavy:' "$OUT/prove-all.log" | sed 's/^/   /'
for f in "$OUT"/prove-*.log; do
  [[ $f == */prove-all.log ]] && continue
  grep -Eq '^(FAILED|failed|unproven)' "$f" && { cat "$f"; fail "a law is not proven ($f)"; }
  grep -q 'sorry' "$f" && fail "sorry in $f"
done
grep '^noabort' "$OUT/prove-api.log" | sed -E 's/ +/ /g' | diff -u tests/noabort.expect - || fail "the @noabort obligations differ from tests/noabort.expect"
tools/dist.sh "$OUT/dist" > /dev/null || fail "--require-noabort (C, wasm --direct, wasm LLVM)"
traps=$(grep -v '^ \*' "$OUT/dist/clever_x509.c" | grep -c '__builtin_trap' || true)
[[ $traps == 0 ]] || fail "the emitted C holds $traps trap instruction(s)"
python3 -I tools/wasm_traps.py "$OUT/dist/clever_x509.wasm" > "$OUT/traps.log" || { cat "$OUT/traps.log"; fail "a trap check is reachable (wasm --direct)"; }
python3 -I tools/wasm_traps.py "$OUT/dist/clever_x509.llvm.wasm" > "$OUT/traps.log" || { cat "$OUT/traps.log"; fail "a trap check is reachable (wasm LLVM)"; }
for target in c wasm; do
  sites=$(python3 -I tools/sites.py src/api.clvr --target $target 2>&1 | grep -c '^src/' || true)
  [[ $sites == 0 ]] || { python3 -I tools/sites.py src/api.clvr --target $target | grep '^src/'; fail "trap sites in src/ ($target)"; }
done
grep -rn 'unsafe' src/*.clvr | grep -v '^\S*:\s*//' | grep -q . && fail "unsafe in src/"
echo "   $(wc -l < tests/noabort.expect | tr -d ' ') exports @noabort(strict); no unsafe; no trap instruction in the C, none reachable in either wasm, no trap site in src/"
cp "$OUT/dist/clever_x509.h" "$OUT/x509.h"; cp "$OUT/dist/clever_x509.c" "$OUT/x509.c"

step "signatures: Wycheproof and libcrypto"
python3 -I tests/vectors/wycheproof.py out/suites/wycheproof > "$OUT/wycheproof.txt" 2> /dev/null
clang -O2 -w -I "$OUT" tests/c/wycheproof.c "$OUT/x509.c" -o "$OUT/wycheproof"
"$OUT/wycheproof" "$OUT/wycheproof.txt"
clang -O2 -w -I "$OUT" -I "$O/include" tests/c/crypto.c "$OUT/x509.c" -L"$O/lib" -lcrypto -Wl,-rpath,"$O/lib" -o "$OUT/crypto"
"$OUT/crypto" -n $((full ? 4 : 1))

step "x509-limbo: native, ASan/UBSan, both wasm modules"
python3 -I tests/limbo/convert.py out/suites/x509-limbo/limbo.json "$OUT/limbo.bin" 2> /dev/null
clang -O2 -w -I "$OUT" -I tests/c tests/c/limbo.c "$OUT/x509.c" -o "$OUT/limbo"
clang -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -w -I "$OUT" -I tests/c tests/c/limbo.c "$OUT/x509.c" -o "$OUT/limbo-asan"
"$OUT/limbo" "$OUT/limbo.bin" > "$OUT/limbo.txt" 2> /dev/null
python3 -I tests/limbo/check.py "$OUT/limbo.txt" tests/limbo/expect.txt
"$OUT/limbo-asan" "$OUT/limbo.bin" > "$OUT/limbo-asan.txt" 2> /dev/null
cmp -s "$OUT/limbo.txt" "$OUT/limbo-asan.txt" || fail "limbo: ASan/UBSan build answers differently"
node tests/wasm/replay.mjs "$OUT/limbo.bin" "$OUT/limbo.txt" "$OUT/dist/clever_x509.wasm" "$OUT/dist/clever_x509.llvm.wasm"

step "fuzzing: generated, mutated and re-signed chains under ASan/UBSan, then in both wasm modules"
clang -O2 -w -I "$O/include" tests/fuzz/gen.c -L"$O/lib" -lcrypto -Wl,-rpath,"$O/lib" -o "$OUT/gen"
if [[ $full == 1 ]]; then seeds=($(seq 1001 1040)); n=5000; else seeds=(101 102); n=5000; fi
: > "$OUT/fuzz.bin"
for s in "${seeds[@]}"; do
  "$OUT/gen" -n $n -s $s > "$OUT/fz.bin" 2> /dev/null
  "$OUT/limbo-asan" "$OUT/fz.bin" > "$OUT/fz-asan.txt" 2> /dev/null || fail "fuzz seed $s: ASan/UBSan"
  "$OUT/limbo" "$OUT/fz.bin" > "$OUT/fz.txt" 2> /dev/null
  cmp -s "$OUT/fz.txt" "$OUT/fz-asan.txt" || fail "fuzz seed $s: ASan/UBSan build answers differently"
  cat "$OUT/fz.bin" >> "$OUT/fuzz.bin"
done
clang -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -w -I "$OUT" tests/c/rawfuzz.c "$OUT/x509.c" -o "$OUT/rawfuzz-asan"
for s in $([[ $full == 1 ]] && echo 1 2 3 || echo 1); do "$OUT/rawfuzz-asan" -n 1000000 -s $s tests/certs | tail -1; done
"$OUT/limbo" "$OUT/fuzz.bin" > "$OUT/fuzz.txt" 2> /dev/null
echo "   $(wc -l < "$OUT/fuzz.txt" | tr -d ' ') cases, $(awk '$4==0' "$OUT/fuzz.txt" | wc -l | tr -d ' ') accepted; ASan/UBSan clean"
node tests/wasm/replay.mjs "$OUT/fuzz.bin" "$OUT/fuzz.txt" "$OUT/dist/clever_x509.wasm" "$OUT/dist/clever_x509.llvm.wasm"

step "differential: OpenSSL 4.1.0, rustls-webpki, Go crypto/x509"
tools/heavy.sh bench/rust/build.sh out/rust > /dev/null
(cd tests/diff/go && go build -o "../../../$OUT/gox509" .)
clang -O2 -w -I "$OUT" -I tests/c -I tests/diff -I bench/rust -I "$O/include" tests/c/diff.c tests/diff/ossl.c "$OUT/x509.c" \
  out/rust/libwebpki_shim.a -L"$O/lib" -lcrypto -Wl,-rpath,"$O/lib" -framework Security -framework CoreFoundation -o "$OUT/diffdrv"
mkdir -p out/diff
for set in limbo fuzz; do
  "$OUT/diffdrv" "$OUT/$set.bin" > out/diff/$set.tsv 2> /dev/null
  "$OUT/gox509" "$OUT/$set.bin" > out/diff/$set.go.txt
  python3 -I tests/diff/report.py out/diff/$set.tsv out/diff/$set.go.txt $([[ $set == limbo ]] && echo --expected) > out/diff/$set.report.txt
  python3 -I tests/diff/alone.py out/diff/$set.tsv out/diff/$set.go.txt tests/diff/accept-alone.txt || fail "$set: clever-x509 accepts what OpenSSL, webpki and Go all reject"
done
sed -n '1,7p' out/diff/limbo.report.txt

step "dist/ is current"
for f in clever_x509.c clever_x509.h clever_x509.wasm clever_x509.llvm.wasm; do
  cmp -s "$OUT/dist/$f" "dist/$f" || fail "dist/$f differs from what the sources and this compiler give: run tools/dist.sh"
done
echo "== all passed"
