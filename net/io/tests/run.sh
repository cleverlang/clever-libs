#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p out/prove-cache
clever=./tools/clever.sh
native=(--exe --llvm --cleverlibc --platform darwin-arm64 --release)

fail() { echo "FAIL: $*" >&2; exit 1; }
expect() {
  local want=$1 got
  shift
  got=$("$@") || fail "$*: $got"
  [[ $got == "$want" ]] || fail "$*: expected '$want', got '$got'"
}

echo '== [1/5] CleverLang checks and strict noabort exports =='
# The one C file is the generated header, which must be current.
sources=$(find . \( -path ./bench/tokio-ref/target -o -path ./out \) -prune -o \( -name '*.c' -o -name '*.h' \) -print)
[[ $sources == ./include/clever_io.h ]] || fail "unexpected C sources: $sources"
"$clever" header src/lib.clvr -o out/clever_io.h
cmp out/clever_io.h include/clever_io.h || fail 'include/clever_io.h is stale'
files=(src/*.clvr tests/*.clvr examples/*.clvr bench/clever/*.clvr)
for file in "${files[@]}"; do
  result=$("$clever" check "$file" 2>&1) || fail "$file: $result"
  [[ $result =~ ^ok:\ [0-9]+\ functions,\ [0-9]+\ laws$ ]] || fail "$file: $result"
done
echo "ok: ${#files[@]} files checked, 0 warnings"
"$clever" c src/lib.clvr --llvm --require-noabort -o out/core.ll
# Check both the strict source contracts and the actual externally visible symbols.
awk '/^export fun / && prev == "@noabort(strict)" { sub(/\(.*/, "", $3); print $3 } { prev=$0 }' src/lib.clvr | sort > out/strict.exports
awk -F '[@(]' '/^define / && !/^define internal / {print $2}' out/core.ll | sort > out/native.exports
sort tests/noabort.expect > out/expected.exports
[[ $(wc -l < out/expected.exports) -eq 15 ]] || fail 'expected 15 exports'
diff -u out/expected.exports out/strict.exports
diff -u out/expected.exports out/native.exports
if grep -En 'call .*@(llvm\.(debug)?trap|abort|clever_trap)\(|^[[:space:]]*unreachable' out/core.ll; then
  fail 'trap in core LLVM IR'
fi
echo 'ok: 15/15 exports @noabort(strict), 0 traps'

echo '== [2/5] Kernel proofs and guard vacuity =='
if sed 's|//.*||' src/*.clvr | grep -E '(^|[^[:alnum:]_])(sorry|axiom|admit)([^[:alnum:]_]|$)'; then
  fail 'proof escape in src/'
fi
"$clever" prove src/laws.clvr -o out/laws.proofs.json --cache out/prove-cache > out/prove.log || { cat out/prove.log; exit 1; }
"$clever" laws src/laws.clvr --vacuity -n 32 > out/vacuity.log || { cat out/vacuity.log; exit 1; }
# Every law must have a kernel BV proof. Guarded laws additionally need BV witnesses
# for both polarities; random sampling alone cannot establish non-vacuity.
awk '
  FNR == NR && /^proven \(clever kernel\)  .*; bv\]$/ { proven[$4]++; next }
  FNR == NR { next }
  /^law .*: no guard / { name=$2 }
  /^bv ok law .*: the guard is false .*true at / { name=$4 }
  !name { next }
  { sub(/:$/, "", name); witnessed[name]++; name="" }
  END {
    for (law in proven) {
      if (proven[law] != 1 || witnessed[law] != 1) { print "Missing proof or witness:", law; exit 1 }
      count++
    }
    if (count != 27) exit 1
  }
' out/prove.log out/vacuity.log || { cat out/prove.log out/vacuity.log; exit 1; }
echo 'ok: 27/27 kernel-proven BV laws, 0 failed, 0 sorry/axiom, 0 vacuous'

echo '== [3/5] Unit tests and chat hub (interpreter + LLVM/cleverlibc) =='
expect 0 "$clever" run tests/unit_core.clvr testCoreAll
expect 0 "$clever" run tests/unit_async.clvr testAsyncAll
expect 584 "$clever" run examples/chat_hub.clvr runChatHub 20
echo 'ok: interpreter core=0 async=0 hub=584'
for name in core async hub; do
  "$clever" c "tests/main_$name.clvr" "${native[@]}" -o "out/main_$name"
done
for threads in 1 4; do
  CLEVER_THREADS=$threads expect 0 ./out/main_core
  CLEVER_THREADS=$threads expect 0 ./out/main_async
  CLEVER_THREADS=$threads expect 584 ./out/main_hub
  echo "ok: ${threads}T core=0 async=0 hub=584"
done

echo '== [4/5] Deterministic seeded simulation =='
sim=examples/sim_chaos.clvr
expect '500 seeds passed (1 distinct result)' "$clever" sim "$sim" --entry gatewaySafe 5 --seeds 500
expect '200 seeds passed (1 distinct result)' "$clever" sim "$sim" --entry simPipeline 5 --seeds 200
if racy=$("$clever" sim "$sim" --entry gatewayRacy 5 --seeds 500 2>&1); then
  fail 'gatewayRacy did not trap'
fi
seed=$(sed -nE 's/^seed ([0-9]+): trap: precondition failed$/\1/p' <<< "$racy")
[[ $seed =~ ^[0-9]+$ ]] || fail "gatewayRacy: $racy"
if replay=$("$clever" run "$sim" gatewayRacy 5 --seed "$seed" 2>&1); then
  fail "gatewayRacy replay passed on seed $seed"
fi
[[ $replay == 'trap: precondition failed' ]] || fail "gatewayRacy replay: $replay"
echo "ok: gatewaySafe 500/500, simPipeline 200/200, gatewayRacy trapped and replayed on seed $seed"

echo '== [5/5] Live filesystem, networking and timers (LLVM/cleverlibc) =='
for name in test_fs_live test_async_net_live; do
  "$clever" c "tests/$name.clvr" "${native[@]}" -o "out/$name"
done
scratch=$(mktemp -d "$PWD/out/live.XXXXXX")
trap 'rm -rf "$scratch"' EXIT
for threads in 1 4; do
  mkdir "$scratch/fs$threads" "$scratch/async$threads"
  (cd "$scratch/fs$threads" && CLEVER_THREADS=$threads expect LIVE_FS_NET_OK ../../test_fs_live)
  (cd "$scratch/async$threads" && CLEVER_THREADS=$threads expect LIVE_ASYNC_NET_1000_OK ../../test_async_net_live)
  echo "ok: ${threads}T Fs + UDP + TCP, 1,000 async connections, 1,000 timers, interval, reuseport, Fs.split + sendFile"
done
echo '== ALL CLEVERIO CHECKS PASSED =='
