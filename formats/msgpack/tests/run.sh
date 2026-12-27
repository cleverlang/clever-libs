#!/usr/bin/env bash
# The gate: everything that must hold before a commit.
#
#   tests/run.sh            the fast tier
#   tests/run.sh --full     the long runs: more inputs to the tested laws and the differential test
#
#  1. no `unsafe` or `extern` in src/; the UTF-8 tables of the laws are the vectors'
#  2. laws: every law of src/laws.clvr proven by the kernel; src/tested.clvr passes `clever test`
#     and is exactly tests/tested_laws.txt
#  3. obligations: every export @noabort(strict) and proven, exactly tests/noabort.expect; no
#     trap site for C or wasm; `--require-noabort` builds of both; the wasm has no imports
#  4. exact vectors, every prefix, error rules; differential tests (model, Python msgpack,
#     Rust rmp and rmp-serde, @msgpack/msgpack)
#  5. fuzzing the C under ASan and UBSan, fixed seeds, under a time limit
#  6. include/ is current and git tracks no generated C or wasm; the wasm of tools/dist.sh agrees
#     with the native library; C, Python and Rust hosts call its C
#  7. every code block of README.md is from examples/, which compile and run
#  8. with --full: planted bugs (tests/mutants.py) are caught
#
# Needs: clever, clang, node, npm, cargo, python3. A venv (.venv), tests/js/node_modules and
# tests/rust/target are made from the pinned requirements and lock files.
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
OUT=out/test
rm -rf "$OUT"; mkdir -p "$OUT"
full=0; [[ ${1:-} == --full ]] && full=1
fail() { echo "FAIL: $*"; exit 1; }
step() { echo "== $*"; }

step "sources"
clever --version | sed 's/^/   /'
if grep -nwE 'unsafe|extern' src/*.clvr; then fail "unsafe or extern in src/"; fi
python3 tests/tables.py || fail "UTF-8 tables"

step "laws"
clever prove src/laws.clvr -o "$OUT/laws.proofs.json" > "$OUT/laws.log" 2>&1 || { grep -v '^proven' "$OUT/laws.log" | tail -20; fail "clever prove src/laws.clvr"; }
n=$(grep -c '^proven (clever kernel)' "$OUT/laws.log" || true)
want=$(grep -c '^law ' src/laws.clvr)
[[ $n == "$want" ]] || fail "$n laws proven of $want"
echo "   $n of $want laws proven by the kernel"
grep -E '^law' src/tested.clvr | sed -E 's/^law ([a-z0-9_]+).*/\1/' | diff -u tests/tested_laws.txt - || fail "tests/tested_laws.txt"
clever test src/tested.clvr --n $([[ $full == 1 ]] && echo 50000 || echo 3000) --seed 1 > "$OUT/tested.log" 2>&1 || { cat "$OUT/tested.log"; fail "a tested law fails"; }
grep -q ", 0 failed, 0 untested" "$OUT/tested.log" || { cat "$OUT/tested.log"; fail "a tested law fails"; }
sed 's/^/   /' "$OUT/tested.log"

step "obligations"
clever prove src/api.clvr -o "$OUT/api.proofs.json" > "$OUT/api.log" 2>&1 || { tail -20 "$OUT/api.log"; fail "clever prove src/api.clvr"; }
grep '^noabort' "$OUT/api.log" | sed -E 's/ +/ /g' | diff -u tests/noabort.expect - || fail "noabort obligations"
exports=$(grep -c '^export fun' src/api.clvr)
[[ $(grep -c '^@noabort(strict)$' src/api.clvr) == "$exports" ]] || fail "an export is not @noabort(strict)"
[[ $(grep -c ': noabort: proven$' tests/noabort.expect) == "$exports" ]] || fail "an export is not proven"
echo "   $exports exports @noabort(strict), proven"
for t in c wasm; do
  clever checks src/api.clvr --target $t > "$OUT/sites-$t.log" 2>&1 || { cat "$OUT/sites-$t.log"; fail "clever checks ($t)"; }
  grep -q '^total: 0 sites' "$OUT/sites-$t.log" || { cat "$OUT/sites-$t.log"; fail "trap sites ($t)"; }
  echo "   no trap site ($t)"
done
clever c src/api.clvr --require-noabort -o "$OUT/msgpack.c" > "$OUT/c.log" 2>&1 || { cat "$OUT/c.log"; fail "clever c"; }
[[ -s $OUT/msgpack.c ]] || fail "no C output"
clever header src/api.clvr -o "$OUT/msgpack.h" > /dev/null || fail "clever header"
clever wasm src/api.clvr --require-noabort --direct -o "$OUT/msgpack.wasm" > "$OUT/wasm.log" 2>&1 || { cat "$OUT/wasm.log"; fail "clever wasm"; }
[[ -s $OUT/msgpack.wasm ]] || fail "no wasm output"
node -e 'const m = new WebAssembly.Module(require("fs").readFileSync(process.argv[1]));
  const i = WebAssembly.Module.imports(m).length, e = WebAssembly.Module.exports(m).filter(x => x.name.startsWith("clever_msgpack_")).length;
  console.log(`   wasm: ${e} exports, ${i} imports`); process.exit(i === 0 && e === Number(process.argv[2]) ? 0 : 1)' "$OUT/msgpack.wasm" "$exports" || fail "wasm imports or exports"

step "vectors and differential"
[[ -x .venv/bin/python ]] || python3 -m venv .venv
.venv/bin/pip install -q --disable-pip-version-check -r tests/requirements.txt || fail "pip install"
lib="$PWD/$OUT/libmsgpack.dylib"
# The header is checked on its own: `clever header` writes int64_t, int8_t and uint64_t * where
# the C of `clever c` (0.4.2) defines uint64_t, uint8_t and uint8_t *, so one translation unit
# cannot include both.
echo '#include "msgpack.h"' | clang -std=c11 -Wall -Wextra -Werror -fsyntax-only -I"$OUT" -x c - || fail "clang: header"
clang -std=c11 -O2 -Wall -Wextra -Werror -shared -fPIC "$OUT/msgpack.c" -o "$lib" || fail "clang: C"
export MSGPACK_LIB="$lib"
.venv/bin/python tests/vectors.py $([[ $full == 1 ]] && echo --full) | sed 's/^/   /' || fail "vectors"
for seed in $([[ $full == 1 ]] && echo "1 2 3" || echo 1); do
  .venv/bin/python tests/difftest.py --seed "$seed" --n $([[ $full == 1 ]] && echo 20000 || echo 3000) | sed 's/^/   /' || fail "difftest seed $seed"
done
.venv/bin/python tests/peers.py --n $([[ $full == 1 ]] && echo 10000 || echo 1000) --seed 1 | sed 's/^/   /' || fail "peers"

step "fuzz (ASan, UBSan)"
san=(-std=c11 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all)
clang "${san[@]}" -c "$OUT/msgpack.c" -o "$OUT/msgpack-san.o" || fail "clang: sanitized C"
clang "${san[@]}" -Wall -Wextra -Werror -I"$OUT" tests/fuzz.c "$OUT/msgpack-san.o" -o "$OUT/fuzz" || fail "clang: fuzz.c"
.venv/bin/python tests/vectors.py --corpus "$OUT/corpus.bin" || fail "corpus"
for seed in $([[ $full == 1 ]] && echo "1 2 3" || echo 1); do
  perl -e 'alarm shift; exec @ARGV' 900 "$OUT/fuzz" "$OUT/corpus.bin" "$seed" \
    $([[ $full == 1 ]] && echo "1000000 --full" || echo 100000) | sed 's/^/   /' || fail "fuzz seed $seed"
done

step "dist and hosts"
tools/dist.sh "$OUT/dist" > "$OUT/dist.log" || { cat "$OUT/dist.log"; fail "tools/dist.sh"; }
cmp "$OUT/dist/clever_msgpack.h" include/clever_msgpack.h || fail "include/ is stale: run tools/dist.sh"
if git ls-files . | grep -E '(^|/)dist/|\.wasm$'; then fail "generated files are tracked by git"; fi
echo "   include/ is current"
.venv/bin/python tests/wasm.py "$OUT/dist/clever_msgpack.wasm" | sed 's/^/   /' || fail "wasm against native"
tests/ffi/run.sh "$OUT/ffi" "$OUT/dist" | sed 's/^/   /' || fail "host smoke tests"

step "examples"
python3 tests/readme.py | sed 's/^/   /' || fail "README blocks"
(cd examples/quickstart && clever run main.clvr main) > "$OUT/quickstart.log" 2>&1 && grep -qx ok "$OUT/quickstart.log" || { cat "$OUT/quickstart.log"; fail "examples/quickstart"; }
clang -std=c11 -O2 -Wall -Wextra -Werror -c "$OUT/dist/clever_msgpack.c" -o "$OUT/dist.o"
clang -std=c11 -Wall -Wextra -Werror -Iinclude examples/host.c "$OUT/dist.o" -o "$OUT/host" || fail "clang: examples/host.c"
"$OUT/host" | diff -u <(printf -- '-300\nhi\nerror 3 at 0\n') - || fail "examples/host.c"
echo "   examples/quickstart and examples/host.c run"

if [[ $full == 1 ]]; then
  step "planted bugs"
  .venv/bin/python tests/mutants.py > "$OUT/mutants.log" 2>&1 || { cat "$OUT/mutants.log"; fail "mutants"; }
  sed 's/^/   /' "$OUT/mutants.log"
fi
echo "== ok"
