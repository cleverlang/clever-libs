#!/usr/bin/env bash
# Full verification gate for clever-auth:
#  1. Obligations: clever check; 30 Clever kernel laws (bv/decide); 64 hand-written standalone
#     Lean 4 kernel theorems (0 sorry/axiom/admit/native_decide, audited by AuthProofs.Audit);
#     20/20 @noabort(strict) exports matching tests/noabort.expect; 0 trap sites on C & Wasm;
#     0 __builtin_trap in out/dist/clever_auth.c; 0 reachable trap checks in out/dist/clever_auth.wasm
#     (direct) and out/dist/clever_auth.llvm.wasm (LLVM); 0 `unsafe` in src/.
#  2. Secrets: clever secrets clean; declassify list matches tests/declassify.expect.
#  3. Official RFC & attack vectors (RFC 8949, RFC 4648, RFC 4231, RFC 9052, RFC 7515/7519,
#     WebAuthn/FIDO2) at -O3 -mcpu=native AND under ASan/UBSan.
#  4. 205,000-case ASan/UBSan differential fuzzing vs ciborium 0.2.2, coset 0.3.8,
#     jsonwebtoken 10.4.0, OpenSSL 4.1.0, and Rust WebAuthn stack.
#  5. WebAssembly verification (--no-maglev) on BOTH direct & LLVM Wasm modules.
#  6. header reproducibility: tools/dist.sh regenerates include/ byte-for-byte.
set -euo pipefail
cd "$(dirname "$0")/.."

export CLEVER_TV=strict
export PATH="$HOME/.elan/bin:$PATH"
C=tools/clever.sh
OUT=out/gate
mkdir -p "$OUT"
OSSL_PREFIX=${OSSL_PREFIX:-/opt/homebrew/opt/openssl@4}
FUZZ_SCALE=${1:-1}

fail() { echo "FAIL: $*" >&2; exit 1; }
step() { echo "== $*"; }

step "1. obligations, proofs, safety & zero traps"
$C check src/api.clvr > /dev/null
unsafe_hits=$(awk '{ sub(/\/\/.*/, ""); if (/\bunsafe\b/) print FILENAME ":" NR ":" $0 }' src/*.clvr || true)
[[ -z $unsafe_hits ]] || fail "unsafe found in src/: $unsafe_hits"

tools/heavy.sh tools/prove.sh src/laws.clvr "$OUT/laws.proofs.json" > "$OUT/laws.log" 2>&1 \
  || { cat "$OUT/laws.log"; fail "clever prove src/laws.clvr"; }
if grep -Eq '^(FAILED|failed|unproven)' "$OUT/laws.log"; then cat "$OUT/laws.log"; fail "unproven law"; fi
echo "   src/laws.clvr: $(grep -c '^proven' "$OUT/laws.log") Clever kernel laws proven"

tools/heavy.sh tools/prove.sh src/api.clvr "$OUT/api.proofs.json" > "$OUT/api_prove.log" 2>&1 \
  || { cat "$OUT/api_prove.log"; fail "clever prove src/api.clvr"; }
grep '^noabort' "$OUT/api_prove.log" | sed -E 's/ +/ /g' | diff -u tests/noabort.expect - \
  || fail "@noabort obligations differ from tests/noabort.expect"
echo "   $(wc -l < tests/noabort.expect | tr -d ' ')/20 exports @noabort(strict)"

for target in c wasm; do
  sites=$(python3 -I tools/sites.py src/api.clvr --target "$target" 2>&1 | grep -c '^src/' || true)
  [[ $sites == 0 ]] || { python3 -I tools/sites.py src/api.clvr --target "$target"; fail "trap sites on $target"; }
done
echo "   tools/sites.py: 0 trap sites in src/ on both C and Wasm"

bad_lean=$(grep -rnE '\b(sorry|admit|native_decide)\b|^axiom\b' proofs/AuthProofs.lean proofs/AuthProofs/ || true)
[[ -z $bad_lean ]] || fail "forbidden Lean construct: $bad_lean"
tools/heavy.sh bash -c 'cd proofs && lake build AuthProofs AuthProofs.Audit' > "$OUT/lean.log" 2>&1 \
  || { cat "$OUT/lean.log"; fail "Lean 4 proofs build"; }
echo "   proofs/: Lean 4 kernel build + Axiom Audit clean (64 hand-written theorems, 0 forbidden axioms)"

step "2. secrets & declassify audit"
python3 -I tools/declassify.py src | diff -u tests/declassify.expect - \
  || fail "declassify list differs from tests/declassify.expect"
$C secrets src/api.clvr > "$OUT/secrets.log" 2>&1 || { cat "$OUT/secrets.log"; fail "clever secrets"; }
echo "   clever secrets clean; $(wc -l < tests/declassify.expect | tr -d ' ') audited declassify site"

step "3. header reproducibility & trap audit"
tools/heavy.sh tools/dist.sh "$OUT/dist"
cmp -s "$OUT/dist/clever_auth.h" include/clever_auth.h || fail "include/clever_auth.h differs from what the sources and this compiler give: run tools/dist.sh"
traps=$(grep -v '^ \*' "$OUT/dist/clever_auth.c" | grep -c '__builtin_trap' || true)
[[ $traps == 0 ]] || fail "$OUT/dist/clever_auth.c has $traps __builtin_trap"
python3 -I tools/wasm_traps.py "$OUT/dist/clever_auth.wasm" > "$OUT/traps_direct.log" \
  || { cat "$OUT/traps_direct.log"; fail "reachable trap in $OUT/dist/clever_auth.wasm"; }
python3 -I tools/wasm_traps.py "$OUT/dist/clever_auth.llvm.wasm" > "$OUT/traps_llvm.log" \
  || { cat "$OUT/traps_llvm.log"; fail "reachable trap in $OUT/dist/clever_auth.llvm.wasm"; }
echo "   include/ current; 0 C traps; 0 reachable trap checks in both Wasm modules"

step "4. RFC & attack vectors (-O3 + ASan/UBSan)"
tools/heavy.sh bash -c "
  set -euo pipefail
  (cd bench/rust && cargo build --release --quiet)
  clang -O3 -mcpu=native -w -I include -I bench/rust tests/c/test_vectors.c "$OUT/dist/clever_auth.c" bench/rust/target/release/librust_auth.a -o $OUT/test_vectors
  $OUT/test_vectors
  clang -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -w -I include -I bench/rust tests/c/test_vectors.c "$OUT/dist/clever_auth.c" bench/rust/target/release/librust_auth.a -o $OUT/test_vectors_asan
  $OUT/test_vectors_asan
"

echo "   $(tests/p256.sh)"

step "5. ASan/UBSan differential fuzzing (205,000 cases vs ciborium, coset, jsonwebtoken, OpenSSL 4.1.0)"
tools/heavy.sh bash -c "
  set -euo pipefail
  clang -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -w \
    -I include -I bench/rust -I $OSSL_PREFIX/include \
    tests/c/fuzz_diff.c "$OUT/dist/clever_auth.c" bench/rust/target/release/librust_auth.a \
    -L$OSSL_PREFIX/lib -lcrypto -Wl,-rpath,$OSSL_PREFIX/lib \
    -o $OUT/fuzz_diff_asan
  $OUT/fuzz_diff_asan $FUZZ_SCALE
"

step "6. WebAssembly verification (--no-maglev, both Wasm modules)"
node --no-maglev tests/wasm/test_wasm.mjs "$OUT/dist/clever_auth.wasm"
node --no-maglev tests/wasm/test_wasm.mjs "$OUT/dist/clever_auth.llvm.wasm"

echo "ALL GATE CHECKS PASSED!"
