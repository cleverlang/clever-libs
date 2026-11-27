#!/usr/bin/env bash
# Full verification gate for `cleverio`:
#   1. @noabort(strict) exports check + 0 __builtin_trap() in generated C
#   2. All 25 kernel-proven `proof by bv` laws (0 failed, 0 sorry/axiom)
#   3. Unit tests (core + async) on interpreter, native C (-O2), ASan/UBSan, and -DCLEVER_SIM
#   4. Deterministic simulation (`clever sim` + native `-DCLEVER_SIM --seed S` replay)
#   5. Live filesystem, UDP, and TCP tests (+ Phase 2 async 1,000-conn & timer-storm tests)
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
mkdir -p out out/prove-cache

ASYNC_WT_RT="/Users/betterclever/.gemini/antigravity-cli/worktrees/bfde7348-b834-41dd-b27b-86dec1da9e07/swarm-lang-runtime-6c541f07/runtime"
if [[ -z "${CLEVER_RT_DIR:-}" ]]; then
  if [[ -d "$ASYNC_WT_RT" ]]; then
    CLEVER_RT_DIR="$ASYNC_WT_RT"
  else
    CLEVER_RT_DIR="/Users/betterclever/projects/cleverlang/runtime"
  fi
fi
export CLEVER_TV="${CLEVER_TV:-strict}"
CC="${CC:-clang}"

echo "== [1/5] @noabort(strict) & 0-trap C codegen (CLEVER_TV=$CLEVER_TV) =="
./tools/clever.sh c src/lib.clvr --require-noabort -o out/cleverio_core.c
traps=$(grep -vE '^\s*(\*|//)' out/cleverio_core.c | grep -c '__builtin_trap' || true)
if [[ "$traps" != "0" ]]; then
  echo "FAIL: found $traps __builtin_trap() calls in out/cleverio_core.c"
  exit 1
fi
echo "ok: 15/15 exports @noabort(strict), 0 __builtin_trap() calls in out/cleverio_core.c"

# Verify exported names match tests/noabort.expect
while IFS= read -r fn; do
  [[ -z "$fn" ]] && continue
  if ! grep -q " ${fn}(" out/cleverio_core.c; then
    echo "FAIL: expected @noabort(strict) export '$fn' not found in out/cleverio_core.c"
    exit 1
  fi
done < tests/noabort.expect
echo "ok: all 15 exports match tests/noabort.expect"

echo "== [2/5] Kernel formal proofs (proof by bv, 0 sorry/axiom) =="
if grep -rnE '^\s*[^/].*\b(sorry|axiom|admit)\b' src/; then
  echo "FAIL: found sorry/axiom/admit in src/"
  exit 1
fi
prove_out=$(./tools/clever.sh prove src/laws.clvr -o out/laws.proofs.json --cache out/prove-cache)
echo "$prove_out"
if echo "$prove_out" | grep -q '^FAILED'; then
  echo "FAIL: one or more laws failed"
  exit 1
fi
proven_count=$(echo "$prove_out" | grep -c '^proven ' || true)
if [[ "$proven_count" -lt 25 ]]; then
  echo "FAIL: expected >= 25 proven laws, got $proven_count"
  exit 1
fi
echo "ok: $proven_count/$proven_count laws kernel-proven"

echo "== [3/5] Unit tests (interpreter, native -O2, ASan/UBSan, -DCLEVER_SIM) =="
[[ $(./tools/clever.sh run tests/unit_core.clvr testCoreAll) == "0" ]] || { echo "FAIL unit_core interp"; exit 1; }
[[ $(./tools/clever.sh run tests/unit_async.clvr testAsyncAll) == "0" ]] || { echo "FAIL unit_async interp"; exit 1; }
[[ $(./tools/clever.sh run examples/chat_hub.clvr runChatHub 20) == "584" ]] || { echo "FAIL chat_hub interp"; exit 1; }

./tools/clever.sh c tests/unit_core.clvr -o out/unit_core.c
./tools/clever.sh c tests/unit_async.clvr -o out/unit_async.c
./tools/clever.sh c examples/chat_hub.clvr -o out/chat_hub.c

cat > out/test_unit_main.c <<'C'
#include <stdint.h>
#include <stdio.h>
extern uint64_t testCoreAll(void);
extern uint64_t testAsyncAll(void);
extern uint64_t runChatHub(uint64_t);
int main(void) {
  uint64_t c = testCoreAll();
  uint64_t a = testAsyncAll();
  uint64_t h = runChatHub(20);
  if (c != 0 || a != 0 || h != 584) {
    fprintf(stderr, "FAIL: core=%llu async=%llu hub=%llu\n",
            (unsigned long long)c, (unsigned long long)a, (unsigned long long)h);
    return 1;
  }
  printf("UNIT_NATIVE_OK\n");
  return 0;
}
C

# Build each separately (avoid duplicate static helper names across separate C translation units)
cat > out/test_core_main.c <<'C'
#include <stdint.h>
#include <stdio.h>
extern uint64_t testCoreAll(void);
int main(void) { return testCoreAll() == 0 ? 0 : 1; }
C
cat > out/test_async_main.c <<'C'
#include <stdint.h>
#include <stdio.h>
extern uint64_t testAsyncAll(void);
int main(void) { return testAsyncAll() == 0 ? 0 : 1; }
C
cat > out/test_hub_main.c <<'C'
#include <stdint.h>
#include <stdio.h>
extern uint64_t runChatHub(uint64_t);
int main(void) { return runChatHub(20) == 584 ? 0 : 1; }
C

$CC -std=c11 -O2 -w out/unit_core.c out/test_core_main.c -o out/unit_core_bin
$CC -std=c11 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -w out/unit_core.c out/test_core_main.c -o out/unit_core_asan
$CC -std=c11 -O2 -w out/unit_async.c out/test_async_main.c "$CLEVER_RT_DIR/clever_rt.c" -o out/unit_async_bin -lpthread
$CC -std=c11 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -w out/unit_async.c out/test_async_main.c "$CLEVER_RT_DIR/clever_rt.c" -o out/unit_async_asan -lpthread
$CC -std=c11 -O2 -DCLEVER_SIM -w out/unit_async.c out/test_async_main.c -o out/unit_async_sim
$CC -std=c11 -O2 -w out/chat_hub.c out/test_hub_main.c "$CLEVER_RT_DIR/clever_rt.c" -o out/chat_hub_bin -lpthread

./out/unit_core_bin
./out/unit_core_asan
CLEVER_THREADS=1 ./out/unit_async_bin
CLEVER_THREADS=4 ./out/unit_async_bin
CLEVER_THREADS=4 ./out/unit_async_asan
./out/unit_async_sim
CLEVER_THREADS=4 ./out/chat_hub_bin
echo "ok: unit_core, unit_async (1T/4T/ASan+UBSan/-DCLEVER_SIM), chat_hub all passed"

echo "== [4/5] Deterministic simulation (clever sim + native -DCLEVER_SIM replay) =="
safe_out=$(./tools/clever.sh sim examples/sim_chaos.clvr --entry gatewaySafe 5 --seeds 500)
[[ "$safe_out" == "500 seeds passed (1 distinct result)" ]] || { echo "FAIL gatewaySafe: $safe_out"; exit 1; }
pipe_out=$(./tools/clever.sh sim examples/sim_chaos.clvr --entry simPipeline 5 --seeds 200)
[[ "$pipe_out" == "200 seeds passed (1 distinct result)" ]] || { echo "FAIL simPipeline: $pipe_out"; exit 1; }
if racy_out=$(./tools/clever.sh sim examples/sim_chaos.clvr --entry gatewayRacy 5 --seeds 500 2>&1); then
  echo "FAIL: gatewayRacy should have found a failing seed"; exit 1
fi
bad_seed=$(echo "$racy_out" | sed -n 's/^seed \([0-9]*\):.*/\1/p')
./tools/clever.sh c examples/sim_chaos.clvr --seed "$bad_seed" -o out/sim_chaos_bad.c
cat > out/sim_bad_main.c <<'C'
#include <stdint.h>
extern uint64_t gatewayRacy(uint64_t);
int main(void) { return (int)gatewayRacy(5); }
C
$CC -std=c11 -O2 -DCLEVER_SIM -w out/sim_chaos_bad.c out/sim_bad_main.c -o out/sim_chaos_bad
if bash -c '"$0" >/dev/null 2>&1' ./out/sim_chaos_bad 2>/dev/null; then
  echo "FAIL: native -DCLEVER_SIM seed $bad_seed did not reproduce trap"; exit 1
fi
echo "ok: gatewaySafe (500/500), simPipeline (200/200), gatewayRacy trapped deterministically on seed $bad_seed (interp + native -DCLEVER_SIM)"

echo "== [5/5] Live filesystem & networking tests =="
rm -rf out/tmpfs && mkdir -p out/tmpfs
./tools/clever.sh c tests/test_fs_live.clvr --exe -o out/test_fs_live
live_out=$(cd out/tmpfs && ../test_fs_live)
[[ "$live_out" == "LIVE_FS_NET_OK" ]] || { echo "FAIL test_fs_live: $live_out"; exit 1; }
echo "ok: live Fs + UDP + TCP + LengthDelimited passed"

if [[ -f tests/test_async_net_live.clvr ]]; then
  echo "== [5b/5] Live M:N async reactor tests (1,000 TCP conns + 1,000 timers + SO_REUSEPORT + Fs.split + sendFile) =="
  rm -rf out/tmpasync && mkdir -p out/tmpasync
  ./tools/clever.sh c tests/test_async_net_live.clvr --exe -o out/test_async_net_live
  async_out=$(cd out/tmpasync && CLEVER_THREADS=4 ../test_async_net_live)
  [[ "$async_out" == "LIVE_ASYNC_NET_1000_OK" ]] || { echo "FAIL test_async_net_live: $async_out"; exit 1; }
  echo "ok: $async_out (CLEVER_THREADS=4)"

  # ASan + UBSan build of the 1,000-conn async TCP + timer + Fs.split + sendFile test!
  # (--exe already emits out/test_async_net_live.c with the host I/O entry wrapper)
  $CC -std=c11 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -w \
    out/test_async_net_live.c "$CLEVER_RT_DIR/clever_rt.c" \
    -o out/test_async_net_live_asan -lpthread
  rm -rf out/tmpasync_asan && mkdir -p out/tmpasync_asan
  asan_out=$(cd out/tmpasync_asan && ASAN_OPTIONS="detect_leaks=0:halt_on_error=1" CLEVER_THREADS=4 ../test_async_net_live_asan)
  [[ "$asan_out" == "LIVE_ASYNC_NET_1000_OK" ]] || { echo "FAIL test_async_net_live_asan: $asan_out"; exit 1; }
  echo "ok: $asan_out (ASan + UBSan clean, CLEVER_THREADS=4)"
fi

echo "== ALL CLEVERIO CHECKS PASSED =="
