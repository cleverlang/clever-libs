#!/usr/bin/env bash
# Full verification gate for clever-pq:
# Covers Clever and Lean proofs, trap and declassification audits, reproducible
# release artifacts, ACVP vectors, signer fault checks and differential fuzzing.
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ ${CLEVER_PQ_HEAVY_LOCKED:-} != 1 ]]; then
  exec tools/heavy.sh ./tests/run.sh "$@"
fi

export CLEVER_TV=strict
export PATH="$HOME/.elan/bin:$PATH"
C=tools/clever.sh
OUT=out/gate
mkdir -p "$OUT"
OSSL_PREFIX=${OSSL_PREFIX:-/opt/homebrew/opt/openssl@4}
OQS_PREFIX=${OQS_PREFIX:-/opt/homebrew/opt/liboqs}
FASTSLHDSA_PREFIX=${FASTSLHDSA_PREFIX:-../fastslhdsa/zig-out}
RUST_ORACLE=bench/rust/target/release/librust_pq.a
SLH_VECTORS=tests/vectors/slhdsa
native_flag=-march=native
case "$(uname -m)" in arm64|aarch64) native_flag=-mcpu=native ;; esac

fail() { echo "FAIL: $*" >&2; exit 1; }
step() { echo "== $*"; }

step "1. obligations, proofs, safety & zero traps"
$C check src/api.clvr > /dev/null
unsafe_hits=$(awk '{ sub(/\/\/.*/, ""); if (/(^|[^[:alnum:]_])unsafe([^[:alnum:]_]|$)/) print FILENAME ":" FNR ":" $0 }' $(find src -name '*.clvr' | sort))
[[ -z $unsafe_hits ]] || fail "unsafe found in src/: $unsafe_hits"

for f in src/keccak/keccak.clvr src/mlkem/mlkem_arith.clvr src/mldsa/mldsa_arith.clvr src/slhdsa/*.clvr; do
  grep -q '^law ' "$f" || continue
  tools/heavy.sh tools/prove.sh "$f" "$OUT/$(basename "$f" .clvr).proofs.json" > "$OUT/prove.log" 2>&1 \
    || { cat "$OUT/prove.log"; fail "clever prove $f"; }
  if grep -Eq '^(FAILED|failed|unproven)' "$OUT/prove.log"; then cat "$OUT/prove.log"; fail "unproven law in $f"; fi
  echo "   $f: $(grep -c '^proven' "$OUT/prove.log") Clever kernel laws proven"
done

tools/heavy.sh tools/prove.sh src/api.clvr "$OUT/api.proofs.json" > "$OUT/api_prove.log" 2>&1 \
  || { cat "$OUT/api_prove.log"; fail "clever prove src/api.clvr"; }
awk '/^noabort / && $2 !~ /::/ { $1=$1; print }' "$OUT/api_prove.log" | diff -u tests/noabort.expect - \
  || fail "@noabort obligations differ from tests/noabort.expect"
export_count=$(grep -c '^export fun ' src/api.clvr)
pinned_count=$(wc -l < tests/noabort.expect | tr -d ' ')
[[ $export_count == "$pinned_count" ]] || fail "untracked @noabort export"
echo "   $pinned_count/$export_count exports @noabort(strict)"

for target in c wasm; do
  sites=$(python3 -I tools/sites.py src/api.clvr --target "$target")
  [[ -z $sites ]] || { printf '%s\n' "$sites"; fail "trap sites on $target"; }
done
echo "   tools/sites.py: 0 trap sites on both C and Wasm"

# Standalone Lean 4 proofs (0 sorry/axiom/admit/native_decide)
bad_lean=$(grep -rnE '\b(sorry|admit|native_decide)\b|^axiom\b' proofs/PqProofs.lean proofs/PqProofs/ || true)
[[ -z $bad_lean ]] || fail "forbidden Lean construct: $bad_lean"
tools/heavy.sh bash -c 'cd proofs && lake build PqProofs PqProofs.Audit' > "$OUT/lean.log" 2>&1 \
  || { cat "$OUT/lean.log"; fail "Lean 4 proofs build"; }
echo "   proofs/: Lean 4 kernel build + Axiom Audit clean (0 sorry/axiom/admit/native_decide)"

step "2. secrets & declassify audit"
python3 -I tools/declassify.py src | diff -u tests/declassify.expect - \
  || fail "declassify list differs from tests/declassify.expect"
$C secrets src/api.clvr > "$OUT/secrets.log" 2>&1 || { cat "$OUT/secrets.log"; fail "clever secrets"; }
echo "   clever secrets clean; $(wc -l < tests/declassify.expect | tr -d ' ') reviewed functions in tests/declassify.expect"

step "3. header reproducibility & trap audit"
tools/heavy.sh tools/dist.sh "$OUT/dist"
cmp -s "$OUT/dist/clever_pq.h" include/clever_pq.h || fail "include/clever_pq.h differs from what the sources and this compiler give: run tools/dist.sh"
traps=$(grep -v '^ \*' "$OUT/dist/clever_pq.c" | grep -c '__builtin_trap' || true)
[[ $traps == 0 ]] || fail "$OUT/dist/clever_pq.c has $traps __builtin_trap"
python3 -I tools/wasm_traps.py "$OUT/dist/clever_pq.wasm" > "$OUT/traps_direct.log" \
  || { cat "$OUT/traps_direct.log"; fail "reachable trap in $OUT/dist/clever_pq.wasm"; }
python3 -I tools/wasm_traps.py "$OUT/dist/clever_pq.llvm.wasm" > "$OUT/traps_llvm.log" \
  || { cat "$OUT/traps_llvm.log"; fail "reachable trap in $OUT/dist/clever_pq.llvm.wasm"; }
echo "   include/ current; 0 C traps; 0 reachable trap checks in both Wasm modules"

step "4. native ML-KEM, ML-DSA and SLH-DSA ACVP, prepared-key and signer fault tests"
[[ -f $SLH_VECTORS/sha2_128s_keygen.vec ]] ||
  fail "SLH-DSA vectors missing. Run tools/import_slhdsa_acvp.py <fastslhdsa>/vectors/acvp"
native=(-O3 "$native_flag")
sanitized=(-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
for mode in native sanitized; do
  flags=("${native[@]}")
  if [[ $mode == sanitized ]]; then flags=("${sanitized[@]}"); fi
  if [[ $mode == native ]]; then
    clang "${flags[@]}" -w -S "$OUT/dist/clever_pq.c" -o "$OUT/pq-native.s"
    python3 -I tools/check_slhdsa_twins.py "$OUT/pq-native.s"
    clang "$native_flag" -c "$OUT/pq-native.s" -o "$OUT/pq-native.o"
  else
    clang "${flags[@]}" -w -c "$OUT/dist/clever_pq.c" -o "$OUT/pq-$mode.o"
  fi
  for test in test_acvp test_prepared test_slhdsa_acvp test_slhdsa_fault; do
    clang "${flags[@]}" -pthread -I include "tests/c/$test.c" "$OUT/pq-$mode.o" -o "$OUT/$test-$mode"
  done
  "$OUT/test_acvp-$mode" | grep -Fx 'ACVP SUMMARY: 1085 assertions passed, 0 failed'
  "$OUT/test_prepared-$mode" 100 | grep -Fx 'PREPARED SUMMARY: 6500 assertions passed, 0 failed'
  if [[ $mode == native ]]; then
    "$OUT/test_slhdsa_acvp-$mode" | grep -Fx 'SLH-DSA ACVP SUMMARY: 2784 assertions passed, 0 failed'
  else
    "$OUT/test_slhdsa_acvp-$mode" --quick
  fi
  "$OUT/test_slhdsa_fault-$mode"
done

step "5. ASan/UBSan differential fuzzing"
if [[ ! -f $RUST_ORACLE ]]; then tools/heavy.sh bench/rust/build.sh; fi
clang "${sanitized[@]}" -w -I include -I bench/rust -I "$OSSL_PREFIX/include" -I "$OQS_PREFIX/include" \
  tests/c/fuzz_diff.c "$OUT/pq-sanitized.o" "$RUST_ORACLE" \
  -L"$OSSL_PREFIX/lib" -lcrypto -L"$OQS_PREFIX/lib" -loqs \
  -Wl,-rpath,"$OSSL_PREFIX/lib" -Wl,-rpath,"$OQS_PREFIX/lib" -o "$OUT/fuzz_diff_asan"
"$OUT/fuzz_diff_asan" 300 60

[[ -f $FASTSLHDSA_PREFIX/lib/libfastslhdsa.a ]] ||
  fail "set FASTSLHDSA_PREFIX to the fastslhdsa Zig install prefix for the SLH-DSA differential oracle"
clang "${sanitized[@]}" -I include -I "$FASTSLHDSA_PREFIX/include" -I "$OSSL_PREFIX/include" \
  tests/c/fuzz_slhdsa.c "$OUT/pq-sanitized.o" "$FASTSLHDSA_PREFIX/lib/libfastslhdsa.a" \
  -L"$OSSL_PREFIX/lib" -Wl,-rpath,"$OSSL_PREFIX/lib" -lcrypto -o "$OUT/fuzz_slhdsa_asan"
"$OUT/fuzz_slhdsa_asan" 300 1

step "6. WebAssembly verification (--no-maglev, both Wasm modules)"
for wasm in "$OUT/dist/clever_pq.wasm" "$OUT/dist/clever_pq.llvm.wasm"; do
  wasm_log="$OUT/$(basename "$wasm").acvp.log"
  node --no-maglev tests/wasm/test_wasm.mjs "$wasm" | tee "$wasm_log"
  grep -Fxq "WASM ACVP ($wasm): 1085 passed, 0 failed" "$wasm_log" ||
    fail "unexpected ACVP assertion count on $wasm"
  grep -Fxq "WASM PREPARED ACVP ($wasm): 455 passed, 0 failed" "$wasm_log" ||
    fail "unexpected prepared-key ACVP assertion count on $wasm"
  slh_log="$OUT/$(basename "$wasm").slhdsa.log"
  node --no-maglev tests/wasm/test_slhdsa_wasm.mjs "$wasm" | tee "$slh_log"
  grep -Fxq "WASM SLH-DSA ACVP ($wasm): 1248 passed, 0 failed" "$slh_log" ||
    fail "unexpected SLH-DSA assertion count on $wasm"
done

echo "ALL GATE CHECKS PASSED!"
