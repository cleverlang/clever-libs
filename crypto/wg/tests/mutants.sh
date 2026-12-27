#!/usr/bin/env bash
# Are the tests any good? Plants one bug at a time in a copy of src/ and requires
# tests/c/loop.c, tests/c/fuzz.c (20,000 cases) or tests/c/pair.c to fail. Prints KILLED or SURVIVED per bug;
# exit 1 on a survivor. (The laws have their own mutation test: `clever spec-mutate`.)
set -uo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
W=out/mutants; rm -rf $W; mkdir -p $W
bad=0
mutant() {  # NAME FILE PYTHON-REPLACE-FROM TO
  rm -rf $W/src; cp -R src $W/src
  python3 -I - "$W/src/$2" "$3" "$4" <<'P' || { echo "STALE    $1 (text not found)"; bad=1; return; }
import sys
p, a, b = sys.argv[1:]
t = open(p).read()
if t.count(a) < 1: sys.exit(1)
open(p, "w").write(t.replace(a, b, 1))
P
  if ! tools/clever.sh c $W/src/api.clvr -o $W/clever_wg.c > $W/log 2>&1; then echo "KILLED   $1 (does not compile)"; return; fi
  cp include/clever_wg.h $W/
  clang -O1 -w -I$W -Itests/c tests/c/loop.c $W/clever_wg.c -o $W/loop
  clang -O1 -w -I$W -Itests/c tests/c/fuzz.c $W/clever_wg.c -o $W/fuzz
  if ! $W/loop > $W/log 2>&1; then echo "KILLED   $1 (engine tests)"
  elif ! $W/fuzz -n 20000 -s 5 > $W/log 2>&1; then echo "KILLED   $1 (fuzz)"
  elif ! tests/pair.sh $W $W/pair -O1 > $W/log 2>&1; then echo "KILLED   $1 (x25519 pair)"
  else echo "SURVIVED $1"; bad=1; fi
}
mutant "decap ignores the tag" session.clvr 'if (!ok) { return WG_ERR_AUTH }' ''
mutant "accepted counters are not marked" replay.clvr 'w[k] = x | bit' 'w[k] = x'
mutant "the window is one block too wide" replay.clvr 'RP_WINDOW: U64 = 1984u64' 'RP_WINDOW: U64 = 2048u64'
mutant "an advance clears nothing" replay.clvr 'val kept = if (c > last && rpEnters(i, last, c)) { 0u64 } else { w }' 'val kept = w'
mutant "the counter limit is not enforced" replay.clvr 'if (c >= REJECT_AFTER_MESSAGES) { return false }' ''
mutant "TAI64N is not checked" noise.clvr 'if (!taiAfter(ts, tn, st[ST_RX_TAI], st[ST_RX_TAI +% 1u64])) { return WG_ERR_TIMESTAMP }' ''
mutant "a sender's TAI64N may go back" noise.clvr 'if (!taiAfter(ts, tn, st[ST_TX_TAI], st[ST_TX_TAI +% 1u64])) { return WG_ERR_TIMESTAMP }' ''
mutant "mac1 is not checked" noise.clvr 'declassify(ctEq16(m, msg.sub(msg.len - 32u64, 16u64)))' 'true'
mutant "mac2 is not checked" noise.clvr 'if (declassify(ctEq16(m, msg.sub(msg.len - 16u64, 16u64)))) { return true }' 'if (true) { return true }'
mutant "the peer's key is not checked" noise.clvr 'if (!declassify(ctEq32(rs, peer))) { return WG_ERR_PEER }' ''
mutant "the response's tag is ignored" noise.clvr 'if (!aeadOpen(none.sub(0u64, 0u64)' 'if (false && !aeadOpen(none.sub(0u64, 0u64)'
mutant "the cookie's tag is ignored" noise.clvr 'if (!xaeadOpen(pt, tag' 'if (false && !xaeadOpen(pt, tag'
mutant "failed opens leave plaintext (up to 192 bytes)" chacha20poly1305.clvr '    pt.fill(0u8)' ''
mutant "failed opens leave plaintext (above 192 bytes)" chacha8.clvr '    pt.fill(0u8)' ''
mutant "the second DH's zero result spoils the first" x25519.clvr 'val zb = feNonZero(rb[1])' 'val zb = rb[1]'
mutant "erased slots keep their keys" session.clvr '  ks.sub(slotKey(s), 64u64).fill(0u8)' ''
mutant "the handshake's secrets stay" noise.clvr '  ksWipe32(ks, KS_CK)' ''
mutant "expired sessions still send" session.clvr '|| ageMs(st[a + SL_TIME], now) >= REJECT_AFTER_MS) { return WG_ERR_EXPIRED }' ') { return WG_ERR_EXPIRED }'
mutant "the responder sends before confirmation" session.clvr '  st[ST_PREV] = NO_SLOT
  st[ST_NEXT] = s' '  st[ST_PREV] = NO_SLOT
  st[ST_CUR] = s'
mutant "padding is one byte short" session.clvr 'val p = (n +% 15u64) & ~15u64' 'val p = (n +% 14u64) & ~15u64'
mutant "a rejected initiation moves the timestamp" noise.clvr '  mixHash(h, msg.sub(88u64, 28u64))
  val ts = tai.loadBe64(0u64)
  val tn = tai.loadBe32(8u64).toU64()' '  mixHash(h, msg.sub(88u64, 28u64))
  val ts = tai.loadBe64(0u64)
  val tn = tai.loadBe32(8u64).toU64()
  st[ST_RX_TAI +% 1u64] = tn'
mutant "the padding bytes are not checked as IP length" session.clvr 'if (tl >= 20u64 && tl <= n) { tl }' 'if (tl >= 20u64) { tl }'
exit $bad
