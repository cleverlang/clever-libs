#!/usr/bin/env bash
# The gate: everything that must hold before a commit.
#
#   tests/run.sh            a few minutes once proofs are cached
#   tests/run.sh --full     more seeds (oracle 8 x 400,000, crash 6 seeds) and the mutants
#
#  1. obligations: `clever check`; no `unsafe` in src/; `clever prove`: every law proven, or
#     listed in tests/tested_laws.txt and passing `clever test`; every core export
#     @noabort(strict), exactly the lines of tests/noabort.expect; no trap site in the core
#     modules on --target c and --target wasm
#  2. include/ regenerates byte for byte; 0 traps in clever_db_core.c, 0 `unreachable` and 0
#     imports in clever_db_core.wasm
#  3. the core alone under ASan/UBSan: CRC32C reference, limits, damaged buffers
#  4. the differential oracle (std::map), native and ASan/UBSan
#  5. the power-loss torture, native and ASan/UBSan
#  6. the Clever API on memory, MemDev and real files, and hand-built trees, native and ASan/UBSan
#  7. the in-memory database in Node's WebAssembly
# Heavy steps take the host lock (tools/heavy.sh). CLEVER_TV=strict throughout.
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
C=tools/clever.sh
LANG_DIR=${CLEVERLANG:-$PWD/../cleverlang}
OUT=out/test
mkdir -p "$OUT"
full=0; [[ ${1:-} == --full ]] && full=1
fail() { echo "FAIL: $*"; exit 1; }
step() { echo "== $*"; }
ASAN=(-O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=all)

step "obligations"
for f in src/api.clvr src/laws.clvr src/db.clvr src/host.clvr tests/api/main.clvr tests/unit/main.clvr; do $C check "$f" > /dev/null || fail "check $f"; done
! grep -nw unsafe src/*.clvr || fail "unsafe in src/"
tools/heavy.sh tools/prove.sh src/laws.clvr "$OUT/laws.proofs.json" > "$OUT/prove.log" 2>&1 || { cut -c1-200 "$OUT/prove.log"; fail "clever prove"; }
if grep -Eq '^(FAILED|failed)|^prove: killed' "$OUT/prove.log"; then cut -c1-200 "$OUT/prove.log"; fail "a proof fails"; fi
for law in $(grep -E '^unproven' "$OUT/prove.log" | awk '{print $2}'); do
  grep -q "^src/laws.clvr $law\$" tests/tested_laws.txt || fail "law $law is neither proven nor in tests/tested_laws.txt"
  $C test src/laws.clvr --law "$law" --n 20000 > "$OUT/test.log" 2>&1 || { cat "$OUT/test.log"; fail "law $law fails its test"; }
done
laws=$(grep -c '^proven' "$OUT/prove.log"); tested=$(grep -c '^unproven' "$OUT/prove.log" || true)
# the core modules as a package of their own: nothing may be left at all
tools/core_src.sh "$OUT/core"
$C c "$OUT/core/api.clvr" --require-noabort -o "$OUT/core.c" > "$OUT/noabort.log" || { cat "$OUT/noabort.log"; fail "--require-noabort"; }
$C prove "$OUT/core/api.clvr" -o "$OUT/api.proofs.json" --cache out/prove-cache | grep '^noabort' | sed -E 's/ +/ /g' > "$OUT/noabort.txt"
diff -u tests/noabort.expect "$OUT/noabort.txt" || fail "the @noabort obligations differ from tests/noabort.expect"
for t in c wasm; do
  $C checks "$OUT/core/api.clvr" --target $t > "$OUT/checks.$t" || fail "clever checks"
  grep -q '^total: 0 sites' "$OUT/checks.$t" || { cat "$OUT/checks.$t"; fail "trap sites left in the core on --target $t"; }
done
echo "   $laws laws proven, $tested tested; $(wc -l < tests/noabort.expect | tr -d ' ') exports @noabort(strict), proven; 0 core trap sites (c, wasm); 0 unsafe"

step "generated code and include/"
tools/dist.sh "$OUT/dist" > /dev/null
cmp -s "$OUT/dist/clever_db_core.h" include/clever_db_core.h || fail "include/clever_db_core.h differs from what the sources and this compiler give: run tools/dist.sh"
cmp -s "$OUT/dist/clever_db.h" include/clever_db.h || fail "include/clever_db.h differs from what the sources and this compiler give: run tools/dist.sh"
tools/c_traps.sh "$OUT/dist/clever_db_core.c"
tools/wasm_check.sh "$OUT/dist/clever_db_core.wasm"

step "the core under ASan/UBSan"
clang "${ASAN[@]}" -I include tests/c/core_fuzz.c "$OUT/dist/clever_db_core.c" -o "$OUT/core_fuzz"
tools/heavy.sh "$OUT/core_fuzz" $([[ $full == 1 ]] && echo 100000 || echo 10000) 1

cp include/clever_db.h "$OUT/host.h"
clang -O2 -w -c "$OUT/dist/clever_db.c" -o "$OUT/host.o"
clang "${ASAN[@]}" -c "$OUT/dist/clever_db.c" -o "$OUT/host_asan.o"
for t in oracle crash; do
  clang++ -std=c++17 -O2 -w -I "$OUT" tests/cpp/$t.cpp "$OUT/host.o" -o "$OUT/$t"
  clang++ -std=c++17 "${ASAN[@]}" -I "$OUT" tests/cpp/$t.cpp "$OUT/host_asan.o" -o "$OUT/${t}_asan"
done

step "differential oracle"
if [[ $full == 1 ]]; then for s in 1 2 3 4 5 6 7 8; do tools/heavy.sh "$OUT/oracle" 400000 $s | tail -1; done
else tools/heavy.sh "$OUT/oracle" 100000 1; fi
echo "   ASan/UBSan:"; tools/heavy.sh "$OUT/oracle_asan" 60000 2 | tail -1

step "power-loss torture"
if [[ $full == 1 ]]; then for s in 1 2 3 4 5 6; do tools/heavy.sh "$OUT/crash" $s; done
else tools/heavy.sh "$OUT/crash" 1; fi
echo "   ASan/UBSan:"; tools/heavy.sh "$OUT/crash_asan" 7

step "the Clever API: memory, MemDev, files; hand-built trees"
$C c tests/api/main.clvr --exe -o "$OUT/apitest" > /dev/null
(cd "$OUT" && ./apitest) || fail "apitest"
$C c tests/unit/main.clvr --exe -o "$OUT/unit" > /dev/null
"$OUT/unit" || fail "unit"
mkdir -p "$OUT/shim"
printf '#!/bin/sh\nexec /usr/bin/clang -fsanitize=address,undefined -fno-sanitize-recover=all -g "$@"\n' > "$OUT/shim/cc"
chmod +x "$OUT/shim/cc"
CC="$PWD/$OUT/shim/cc" PATH="$PWD/$OUT/shim:$PATH" $C c tests/api/main.clvr --exe --via-c -o "$OUT/apitest_asan" > /dev/null
CC="$PWD/$OUT/shim/cc" PATH="$PWD/$OUT/shim:$PATH" $C c tests/unit/main.clvr --exe --via-c -o "$OUT/unit_asan" > /dev/null
"$OUT/unit_asan" > /dev/null || fail "unit under ASan/UBSan"
for b in apitest_asan unit_asan; do [[ $(nm "$OUT/$b" | grep -c __asan) != 0 ]] || fail "$b is not instrumented"; done
(cd "$OUT" && ./apitest_asan > apitest_asan.log) || { cat "$OUT/apitest_asan.log"; fail "apitest under ASan/UBSan"; }
echo "   the same under ASan/UBSan: $(grep -c '^ok' "$OUT/apitest_asan.log") checks"

step "WebAssembly"
node --no-maglev tests/wasm/smoke.mjs "$OUT/dist/clever_db_core.wasm"

if [[ $full == 1 ]]; then
  step "mutants (do the suites notice planted bugs?)"
  for m in $(python3 -I -c "
import re; print(' '.join(re.findall(r'^    \(\"([a-z0-9-]+)\", \"', open('tests/mutants.py').read(), re.M)))"); do echo "$m"; done > "$OUT/mutants.txt"
  # in groups, so that no one command holds the lock for long
  xargs -n 8 tools/heavy.sh python3 tests/mutants.py < "$OUT/mutants.txt"
  echo "   $(wc -l < "$OUT/mutants.txt" | tr -d ' ') mutants, all noticed"
fi
echo "== all passed"
