#!/usr/bin/env bash
# Are the tests any good? Plants one bug at a time in a copy of src/ and requires the vectors, the
# engine tests or 20,000 fuzz cases to fail. Prints KILLED or SURVIVED per bug; exit 1 on a survivor.
set -uo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
W=out/mutants; mkdir -p $W
bad=0
mutant() {  # NAME FILE FROM TO
  mkdir -p $W/src; rm -f out/mutants/src/*.clvr; cp src/* $W/src/
  python3 -I - "$W/src/$2" "$3" "$4" <<'P' || { echo "STALE    $1 (text not found)"; bad=1; return; }
import sys
p, a, b = sys.argv[1:]
t = open(p).read()
if t.count(a) < 1: sys.exit(1)
open(p, "w").write(t.replace(a, b, 1))
P
  if ! tools/clever.sh c $W/src/api.clvr -o $W/clever_ssh.c > $W/log 2>&1; then echo "INVALID  $1 (does not compile)"; head -3 $W/log; bad=1; return; fi
  cp include/clever_ssh.h $W/
  clang -O1 -w -I$W -Itests/c -c $W/clever_ssh.c -o $W/m.o
  for t in vectors loop fuzz; do clang -O1 -w -I$W -Itests/c tests/c/$t.c $W/m.o -o $W/$t; done
  if ! timeout 120 $W/vectors tests/vectors/openssh.txt tests/vectors/published.txt > $W/log 2>&1; then echo "KILLED   $1 (vectors)"
  elif ! timeout 120 $W/loop > $W/log 2>&1; then echo "KILLED   $1 (engine tests)"
  elif ! timeout 120 $W/fuzz -n 20000 -s 5 > $W/log 2>&1; then echo "KILLED   $1 (fuzz)"
  else echo "SURVIVED $1"; bad=1; fi
}
mutant "chacha ignores the tag" cipher.clvr 'if (bad || !framePadOk(n, padl))' 'if (!framePadOk(n, padl))'
mutant "chacha's small open ignores the tag" cipher.clvr 'if (tagBad(pkt.sub(end, 16u64), tag)) { out.sub(0u64, n - 1u64).fill(0u8); return SSH_ERR_MAC }' ''
mutant "a failed small open leaves the output as it was" cipher.clvr 'if (tagBad(pkt.sub(end, 16u64), tag)) { out.sub(0u64, n - 1u64).fill(0u8); return SSH_ERR_MAC }' 'if (tagBad(pkt.sub(end, 16u64), tag)) { return SSH_ERR_MAC }'
mutant "a small body's last eight bytes go out in the clear" cipher.clvr 'if (p <= 120u64 && 8u64 <= n - p) {' 'if (p <= 120u64 && 8u64 < n - p) {'
mutant "gcm ignores the tag" cipher.clvr 'if (tagBad(pkt.sub(end, 16u64), t)) { return SSH_ERR_MAC }' ''
mutant "the paired GHASH takes the next power's operands" cipher.clvr 'GCM_KK +% 8u64 *% (k & 15u64)' 'GCM_KK +% 8u64 *% ((k +% 1u64) & 15u64)'
mutant "the paired GHASH swaps its two blocks" cipher.clvr 'val x = shuffle2(b, a, 0, 2) ^ shuffle2(b, a, 1, 3)' 'val x = shuffle2(a, b, 0, 2) ^ shuffle2(a, b, 1, 3)'
mutant "gcm's small seal masks the body with the tag's block" cipher.clvr 'xorIn(out.sub(4u64, n), first, 16u64)' 'xorIn(out.sub(4u64, n), first, 0u64)'
mutant "gcm's batches start a block late" cipher.clvr 'ctx, iv0, iv1, 9u32)' 'ctx, iv0, iv1, 10u32)'
mutant "gcm's whole groups start a block late" cipher.clvr 'ctrAt(b0, 2u32), ctrAt(b0, 3u32)' 'ctrAt(b0, 3u32), ctrAt(b0, 3u32)'
mutant "gcm's sealed groups are not hashed" cipher.clvr 'if (hash) { y = group16(ctx, y, o.sub(at, 256u64)) }' ''
mutant "GHASH takes the high product from the low lanes" cipher.clvr 'hi ^ clmulLo(x, s))' 'hi ^ clmulHi(x, s))'
mutant "the stitched GHASH skips a group" cipher.clvr 'done = done +% 1u64' 'done = done +% 2u64'
mutant "GHASH's Karatsuba operand of the next power" cipher.clvr 'GCM_HK +% 16u64 *% (k & 15u64)' 'GCM_HK +% 16u64 *% ((k +% 1u64) & 15u64)'
mutant "AES drops its ninth round" aes.clvr 'for (r in 1u64 until 10u64) { s = aesEncRound' 'for (r in 1u64 until 9u64) { s = aesEncRound'
mutant "the AES key schedule keeps Rcon at 1" aes.clvr '    rcon = rconNext(rcon)' ''
mutant "a failed open leaves plaintext" cipher.clvr 'if (n - 1u64 <= out.len) { out.sub(0u64, n - 1u64).fill(0u8) }' ''
mutant "the MAC skips the length field" cipher.clvr 'var from = 0u64
  if (n > 512u64) {
    val chunks' 'var from = if (n <= 512u64) { 4u64 } else { 0u64 }
  if (n > 512u64) {
    val chunks'
mutant "NEWKEYS does not reset the sequence number" kex.clvr 'if (msg == MSG_NEWKEYS) { 0u64 } else { seq +% 1u64 }' 'seq +% 1u64'
mutant "IGNORE is allowed in the first exchange" kex.clvr '&& !initial && msg >= 1u64' '&& msg >= 1u64'
mutant "a first packet other than KEXINIT is allowed" kex.clvr 'else { PH_BAD }

// The sequence number' 'else if (phase == PH_KEXINIT) { PH_KEXINIT } else { PH_BAD }

// The sequence number'
mutant "strict kex is optional" session.clvr 'if (st[ST_RX_INIT] == 1u64 && (r[3] != 1u64 || st[ST_RX_SEQ] != 0u64)) { return SSH_ERR_STRICT }' ''
mutant "the message filter is gone" session.clvr 'if (ph == PH_BAD) { return SSH_ERR_STRICT }' ''
mutant "the marker of the wrong side counts" kex.clvr 'if (server) { !isErr(ki[4]) } else { !isErr(ki[5]) }' '!isErr(ki[4]) || !isErr(ki[5])'
mutant "sequence numbers wrap" kex.clvr 'seq < 0xFFFFFFFFu64' 'seq < 0x1FFFFFFFFu64'
mutant "the GCM counter wraps" session.clvr 'if (!seqUsable(seq) || !seqUsable(st[ST_RX_COUNT])) { return die' 'if (!seqUsable(seq)) { return die'
mutant "the host signature is not checked" session.clvr 'if (!ed25519Verify(host, sig, h)) { return SSH_ERR_SIG }' ''
mutant "the pinned host key is not compared" session.clvr 'if (!bytesAre(pb, PB_HOST, 32u64, host)) { return SSH_ERR_HOSTKEY }' ''
mutant "NEWKEYS is sent before the host key is accepted" session.clvr 'if (!server && st[ST_HOST] != 2u64) { return SSH_ERR_HOSTKEY }' ''
mutant "a low-order share is accepted" kex.clvr '!declassify(zero)' 'declassify(zero) || true'
mutant "the encapsulation key is not checked" kex.clvr 'if (!mlkem768CheckEk(ek)) { return SSH_ERR_KEX }' ''
mutant "K_PQ and K_CL swapped" kex.clvr 'b.sub(0u64, 32u64).copyFrom(pq)
  b.sub(32u64, 32u64).copyFrom(cl)' 'b.sub(0u64, 32u64).copyFrom(cl)
  b.sub(32u64, 32u64).copyFrom(pq)'
mutant "K's leading zeros are kept" wire.clvr 'val z = declassify(zs)' 'val z = declassify(zs >> 1)'
mutant "K's sign byte is missing" wire.clvr 'val sign = declassify(top >> 7).toU64()' 'val sign = declassify(top >> 7).toU64() & 0u64'
mutant "the session id follows re-exchanges" session.clvr 'if (st[ST_SID] == 0u64) {
    pb.sub' 'if (st[ST_SID] <= 1u64) {
    pb.sub'
mutant "the request's signature is not checked" auth_chan.clvr 'if (!ed25519Verify(pk, sb, t.sub(0u64, n))) { return SSH_ERR_SIG }' ''
mutant "the signature is not bound to the session" auth_chan.clvr 'val s = putStr(t, 0u64, sid)
  if (sig' 'val s = 36u64
  if (sig'
mutant "the session id is not checked when one is given" api.clvr '  sid.copyFrom(pb.sub(PB_SID, 32u64))
  authRead(m, sid, pk, ev)' '  authRead(m, sid, pk, ev)'
mutant "channels work before authentication" session.clvr 'if (msg >= 80u64 && st[ST_AUTH] != 2u64) { return SSH_ERR_STATE }' ''
mutant "an unasked USERAUTH_SUCCESS counts" session.clvr 'if (st[ST_AUTH] != 1u64) { return SSH_ERR_STATE }' ''
mutant "a dead session keeps its keys" session.clvr '  ks.fill(0u8)
  e' '  e'
mutant "windows overflow" auth_chan.clvr 'n <= WIN_MAX -% w) { w +% n }' 'n <= WIN_MAX) { w +% n }'
mutant "data beyond the window is taken" auth_chan.clvr 'if (n <= w && n <= max && w <= WIN_MAX)' 'if (n <= max && w <= WIN_MAX)'
mutant "data beyond the maximum is taken" auth_chan.clvr 'if (n <= w && n <= max && w <= WIN_MAX)' 'if (n <= w && w <= WIN_MAX)'
mutant "data after EOF is taken" auth_chan.clvr 'if ((f & 2u64) != 0u64) { return SSH_ERR_CHANNEL }' ''
mutant "a non-canonical mpint is taken" wire.clvr 'else if (n == 1u64) { b0 != 0u64 }' 'else if (n == 1u64) { true }'
mutant "padding of 3 bytes is taken" wire.clvr 'p >= 4u64 && p < 256u64' 'p >= 3u64 && p < 256u64'
mutant "padding is a byte short" wire.clvr '(n +% 5u64 +% hdr)) & (block' '(n +% 6u64 +% hdr)) & (block'
mutant "unaligned lengths are taken" wire.clvr '&& ((n +% hdr) & (block -% 1u64)) == 0u64' ''
mutant "empty names are taken" wire.clvr 'n >= 1u64 && n <= 64u64' 'n <= 64u64'
mutant "the server prefers its own order" kex.clvr 'r[0] = pick3(ki[1], ki[2], ki[3], server)' 'r[0] = pick3(ki[1], ki[2], ki[3], false)'
mutant "the key file's public keys may differ" auth_chan.clvr 'if (!binIs(b, k0 +% 4u64, 32u64, pk) || !binIs(b, s0 +% 36u64, 32u64, pk)) { return SSH_ERR_FORMAT }' ''
mutant "the key file's padding is not checked" auth_chan.clvr 'if (declassify(d != 0u8)) { return SSH_ERR_FORMAT }' ''
mutant "the key file's seed may be another key's" auth_chan.clvr 'if (!bytesAre(own, 0u64, 32u64, pk)) {' 'if (false) {'
mutant "the announced size does not bind" session.clvr 'if (st[ST_NEED] != 0u64 && st[ST_NEED] != pkt.len) { return die(st, ks, SSH_ERR_SIZE) }' ''
exit $bad
