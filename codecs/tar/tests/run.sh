#!/usr/bin/env bash
# Full verification gate for clever-tar:
#  1. Obligations: clever check; 0 `unsafe` in src/; 15 Clever kernel laws (src/laws.clvr);
#     13/13 @noabort(strict) exports matching tests/noabort.expect; 0 trap sites on BOTH C & Wasm;
#     69 standalone Lean 4 kernel theorems + Axiom Audit (0 sorry/axiom/admit/native_decide).
#  2. header reproducibility & trap audit: tools/dist.sh regenerates the C, header and Wasm
#     byte-for-byte under CLEVER_TV=strict; 0 __builtin_trap in out/dist/clever_tar.c;
#     0 reachable trap checks in BOTH out/dist/clever_tar.wasm and out/dist/clever_tar.llvm.wasm.
#  3. Unit, spec, interop & anti-smuggling tests (67 assertions) at -O3 -mcpu=native AND ASan/UBSan.
#  4. ASan/UBSan differential fuzzing (5,000 valid 3-way + 250,000 mutated/adversarial archives)
#     against libarchive 3.8.11 and Rust tar 0.4.46.
#  5. WebAssembly verification (--no-maglev) on BOTH out/dist/clever_tar.wasm and out/dist/clever_tar.llvm.wasm.
set -euo pipefail
cd "$(dirname "$0")/.."

export CLEVER_TV=strict
export PATH="$HOME/.elan/bin:$PATH"
C=tools/clever.sh
OUT=out/gate
mkdir -p "$OUT"
LA_PREFIX=${LA_PREFIX:-/opt/homebrew/opt/libarchive}

fail() { echo "FAIL: $*" >&2; exit 1; }
step() { echo "== $*"; }

step "1. obligations, proofs, safety & zero traps"
$C check src/api.clvr > /dev/null
$C check src/laws.clvr > /dev/null
unsafe_hits=$(awk '{ sub(/\/\/.*/, ""); if (/\bunsafe\b/) print FILENAME ":" NR ":" $0 }' $(find src -name '*.clvr' | sort) || true)
[[ -z $unsafe_hits ]] || fail "unsafe found in src/: $unsafe_hits"

tools/heavy.sh tools/prove.sh src/laws.clvr "$OUT/laws.proofs.json" > "$OUT/laws_prove.log" 2>&1 \
  || { cat "$OUT/laws_prove.log"; fail "clever prove src/laws.clvr"; }
if grep -Eq '^(FAILED|failed|unproven)' "$OUT/laws_prove.log"; then cat "$OUT/laws_prove.log"; fail "unproven law in src/laws.clvr"; fi
echo "   src/laws.clvr: $(grep -c '^proven' "$OUT/laws_prove.log") Clever kernel laws proven"

tools/heavy.sh tools/prove.sh src/api.clvr "$OUT/api.proofs.json" > "$OUT/api_prove.log" 2>&1 \
  || { cat "$OUT/api_prove.log"; fail "clever prove src/api.clvr"; }
grep '^noabort' "$OUT/api_prove.log" | sed -E 's/ +/ /g' | diff -u tests/noabort.expect - \
  || fail "@noabort obligations differ from tests/noabort.expect"
echo "   $(wc -l < tests/noabort.expect | tr -d ' ')/13 exports @noabort(strict)"

for target in c wasm; do
  sites=$(python3 -I tools/sites.py src/api.clvr --target "$target" 2>&1 | grep -c '^src/' || true)
  [[ $sites == 0 ]] || { python3 -I tools/sites.py src/api.clvr --target "$target"; fail "trap sites on $target"; }
done
echo "   tools/sites.py: 0 trap sites on both C and Wasm"

bad_lean=$(grep -rnE '\b(sorry|admit|native_decide|bv_decide)\b|^axiom\b' proofs/TarProofs.lean proofs/TarProofs/ || true)
[[ -z $bad_lean ]] || fail "forbidden Lean construct: $bad_lean"
tools/heavy.sh bash -c 'cd proofs && lake build TarProofs TarProofs.Audit' > "$OUT/lean.log" 2>&1 \
  || { cat "$OUT/lean.log"; fail "Lean 4 proofs build"; }
echo "   proofs/: $(grep '\[AUDIT PASS\] TOTAL:' "$OUT/lean.log" | sed 's/.*TOTAL: //')"

step "2. header reproducibility & trap audit"
tools/heavy.sh tools/dist.sh "$OUT/dist"
cmp -s "$OUT/dist/clever_tar.h" include/clever_tar.h || fail "include/clever_tar.h differs from what the sources and this compiler give: run tools/dist.sh"
traps=$(grep -v '^ \*' "$OUT/dist/clever_tar.c" | grep -c '__builtin_trap' || true)
[[ $traps == 0 ]] || fail "$OUT/dist/clever_tar.c has $traps __builtin_trap"
python3 -I tools/wasm_traps.py "$OUT/dist/clever_tar.wasm" > "$OUT/traps_direct.log" \
  || { cat "$OUT/traps_direct.log"; fail "reachable trap in $OUT/dist/clever_tar.wasm"; }
python3 -I tools/wasm_traps.py "$OUT/dist/clever_tar.llvm.wasm" > "$OUT/traps_llvm.log" \
  || { cat "$OUT/traps_llvm.log"; fail "reachable trap in $OUT/dist/clever_tar.llvm.wasm"; }
echo "   include/ current; 0 C traps; 0 reachable trap checks in both Wasm modules"

step "3. Unit, spec, interop & anti-smuggling tests (-O3 + ASan/UBSan)"
tools/heavy.sh bash -c "
  set -euo pipefail
  clang -O3 -mcpu=native -w -I include -I bench/rust -I $LA_PREFIX/include \
    tests/c/test_tar.c "$OUT/dist/clever_tar.c" bench/rust/target/release/librust_tar.a \
    -L$LA_PREFIX/lib -larchive -Wl,-rpath,$LA_PREFIX/lib -o $OUT/test_tar
  $OUT/test_tar
  clang -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -w -I include -I bench/rust -I $LA_PREFIX/include \
    tests/c/test_tar.c "$OUT/dist/clever_tar.c" bench/rust/target/release/librust_tar.a \
    -L$LA_PREFIX/lib -larchive -Wl,-rpath,$LA_PREFIX/lib -o $OUT/test_tar_asan
  $OUT/test_tar_asan
"

step "4. ASan/UBSan differential fuzzing vs libarchive 3.8.11 & Rust tar 0.4.46 (255,000 archives)"
tools/heavy.sh bash -c "
  set -euo pipefail
  clang -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -w -I include -I bench/rust -I $LA_PREFIX/include \
    tests/c/fuzz_diff.c "$OUT/dist/clever_tar.c" bench/rust/target/release/librust_tar.a \
    -L$LA_PREFIX/lib -larchive -Wl,-rpath,$LA_PREFIX/lib -o $OUT/fuzz_diff_asan
  $OUT/fuzz_diff_asan 5000 250000 25000
"

step "5. WebAssembly verification (--no-maglev, both Wasm modules)"
node --no-maglev tests/wasm/test_wasm.mjs "$OUT/dist/clever_tar.wasm"
node --no-maglev tests/wasm/test_wasm.mjs "$OUT/dist/clever_tar.llvm.wasm"

echo "ALL GATE CHECKS PASSED!"
