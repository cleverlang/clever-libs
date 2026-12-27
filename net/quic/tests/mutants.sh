#!/usr/bin/env bash
# Are the tests any good? Plants one bug at a time in a copy of src/ and requires the vectors,
# the rules, the recovery tests, the interop tests or the fuzzer (24,000 cases) to fail. Prints KILLED or
# SURVIVED per bug; exit 1 on a survivor. Needs out/rust/libquicrust.a (tests/run.sh builds it).
set -uo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
O=${OPENSSL_ROOT:-/opt/homebrew/opt/openssl@3}
W=out/mutants; rm -rf $W; mkdir -p $W
bad=0
mutant() {  # NAME FILE FROM TO
  rm -rf $W/src; cp -R src $W/src
  python3 -I - "$W/src/$2" "$3" "$4" <<'P' || { echo "STALE    $1 (text not found)"; bad=1; return; }
import sys
p, a, b = sys.argv[1:]
t = open(p).read()
if t.count(a) < 1: sys.exit(1)
open(p, "w").write(t.replace(a, b, 1))
P
  if ! tools/clever.sh c $W/src/api.clvr -o $W/clever_quic.c > $W/log 2>&1; then echo "KILLED   $1 (does not compile)"; return; fi
  cp include/clever_quic.h $W/
  clang -O1 -w -I$W -c $W/clever_quic.c -o $W/q.o
  clang -O1 -w -I$W -Itests/c -I$O/include tests/c/vectors.c $W/q.o $O/lib/libcrypto.a -o $W/vectors
  clang -O1 -w -I$W -Itests/c tests/c/recovery.c $W/q.o -o $W/recovery
  clang -O1 -w -I$W -Itests/c tests/c/rules.c $W/q.o -o $W/rules
  clang -O1 -w -I$W -Itests/c tests/c/fuzz.c $W/q.o -o $W/fuzz
  clang -O1 -w -I$W -Itests/c -Ibench/rust tests/c/interop.c $W/q.o out/rust/libquicrust.a -lc++ -framework Security -framework CoreFoundation -o $W/interop
  if ! timeout 60 $W/vectors tests/vectors/rfc9001.txt 800 > $W/log 2>&1; then echo "KILLED   $1 (vectors)"
  elif ! timeout 60 $W/rules > $W/log 2>&1; then echo "KILLED   $1 (rules)"
  elif ! timeout 60 $W/recovery > $W/log 2>&1; then echo "KILLED   $1 (recovery)"
  elif ! timeout 60 $W/fuzz -n 24000 -s 5 > $W/log 2>&1; then echo "KILLED   $1 (fuzz)"
  elif ! timeout 60 $W/interop out/ref/quiche/examples/cert.crt out/ref/quiche/examples/cert.key 300 > $W/log 2>&1; then echo "KILLED   $1 (interop)"
  else echo "SURVIVED $1"; bad=1; fi
}
mutant "ChaCha20-Poly1305 hashes one block less of each long chunk" chacha20poly1305.clvr '      lag = 576u64' '      lag = 560u64'
mutant "the ninth ChaCha20 block repeats a counter" chacha20poly1305.clvr 'w[140] = ctr +% 8u32' 'w[140] = ctr +% 7u32'
mutant "GCM ignores the tag" gcm.clvr 'if (declassify(diff != 0u64)) {' 'if (false) {'
mutant "GCM leaves plaintext after a failure" gcm.clvr '    pt.fill(0u8)' ''
mutant "GCM key stream starts at counter 1" gcm.clvr '2u32 +% 8u32 *% i.truncU32()' '1u32 +% 8u32 *% i.truncU32()'
mutant "GHASH takes the high product from the low lanes" gcm.clvr 'hi = hi ^ clmulHi(x, ' 'hi = hi ^ clmulLo(x, '
mutant "AES drops its ninth round" aes.clvr 'for (r in 1u64 until 10u64) { s = aesEncRound' 'for (r in 1u64 until 9u64) { s = aesEncRound'
mutant "the key schedule keeps Rcon at 1" aes.clvr '    rcon = rconNext(rcon)' ''
mutant "ChaCha20-Poly1305 leaves plaintext after a failure" chacha20poly1305.clvr '    pt.fill(0u8)' ''
mutant "ChaCha20-Poly1305 ignores half the tag" chacha20poly1305.clvr ' | (tag.loadLe64(8u64) ^ t1)' ''
mutant "the nonce drops the packet number's high half" header_prot.clvr 'iv1 ^ (swap64(pn) >> 32)' 'iv1 ^ 0u64'
mutant "long headers are masked with 5 bits" header_prot.clvr '{ 0x0Fu64 } else { 0x1Fu64 }))' '{ 0x1Fu64 } else { 0x1Fu64 }))'
mutant "a refused packet stays unmasked" header_prot.clvr '  if (isErr(r)) { hpRestore(pkt, pnOff, n, m) }' ''
mutant "the packet number window is half as wide" header_prot.clvr 'if (candidate +% hwin <= expected &&' 'if (candidate +% (hwin >> 1) <= expected &&'
mutant "packet number length accepts equality" header_prot.clvr 'if (u < 0x80u64) { 1u64 }' 'if (u <= 0x80u64) { 1u64 }'
mutant "the fixed bit is not checked" packet.clvr '  if ((b0 & 0x40u64) == 0u64) { return E_PACKET }
  val ty' '  val ty'
mutant "connection IDs may be longer than 20" packet.clvr 'if (version == VERSION_1 && dl > CID_MAX) { return E_PACKET }' ''
mutant "Retry's tag leaves out the original CID" packet.clvr 'if (i <= odcid.len) { byteAt(odcid, i - 1u64) }' 'if (i <= odcid.len) { 0u64 }'
mutant "key updates change the header key" keys.clvr 'keysInstall(ks, alg, next, true)' 'keysInstall(ks, alg, next, false)'
mutant "ACK ranges may touch" frame.clvr 'small >= 2u64 +% gap && small -% gap -% 2u64 >= len' 'small >= 1u64 +% gap && small -% gap -% 1u64 >= len'
mutant "STREAM's end may pass 2^62" frame.clvr 'if (!fits(b, q, len) || off +% len > PN_MAX) { return E_FRAME }' 'if (!fits(b, q, len)) { return E_FRAME }'
mutant "an empty NEW_TOKEN is taken" frame.clvr 'if (isErr(len) || len == 0u64 ||' 'if (isErr(len) ||'
mutant "retire prior to may exceed the sequence" frame.clvr 'if (c > a || q2 >= b.len)' 'if (q2 >= b.len)'
mutant "CRYPTO is allowed in 0-RTT" frame.clvr '0x35FF_FF33u64' '0x35FF_FF73u64'
mutant "the packed ACK decoder drops a gap" frame.clvr 'val h3 = ackNextHi(l2, (w >> 48) & 63u64)' 'val h3 = ackNextHi(l2, (w >> 40) & 63u64)'
mutant "the packed ACK encoder takes a length of 64" frame.clvr '| g3 | l3) >= 64u64)' '| g3 | l3) > 64u64)'
mutant "varints encoded in fours may pass 2^62" frame.clvr '(v[0] | v[1] | v[2] | v[3]) <= PN_MAX' '(v[0] | v[1] | v[2]) <= PN_MAX'
mutant "8-byte varints lose their top bits" varint.clvr 'inline fun viOfWord8(w: U64): U64 = w & PN_MAX' 'inline fun viOfWord8(w: U64): U64 = w & 0x0FFF_FFFF_FFFF_FFFFu64'
mutant "reordering of two is loss" recovery.clvr 'largest -% pn >= 3u64' 'largest -% pn >= 2u64'
mutant "the time threshold is 1 RTT" recovery.clvr 'maxU(m +% m / 8u64, GRANULARITY)' 'maxU(m, GRANULARITY)'
mutant "rttvar forgets faster" recovery.clvr '(rttvar *% 3u64) / 4u64' '(rttvar *% 2u64) / 4u64'
mutant "PTO leaves out max_ack_delay" recovery.clvr 'duration = timeAdd(duration, backoff(get(st, R_MAX_ACK_DELAY), back))' 'duration = duration +% 0u64'
mutant "bytes in flight survive a loss" recovery.clvr '        unflight(st, sp, w)
        if (((w >> 32) & SF_INFLIGHT) != 0u64) { lastSent' '        if (((w >> 32) & SF_INFLIGHT) != 0u64) { lastSent'
mutant "a recovery period reacts to every loss" recovery.clvr '  if (sent <= st[R_RECOVERY]) { return }
  val cwnd = minU(st[R_CWND], CWND_MAX)
  st[R_RECOVERY] = now' '  val cwnd = minU(st[R_CWND], CWND_MAX)
  st[R_RECOVERY] = now'
mutant "CUBIC reduces by half" recovery.clvr 'st[R_SSTHRESH] = cwnd *% 7u64 / 10u64' 'st[R_SSTHRESH] = cwnd / 2u64'
mutant "an unsent packet may be acknowledged" recovery.clvr 'if (top >= get(st, sp +% RS_HI)) { return E_PROTOCOL }' 'if (top >= get(st, sp +% RS_HI) +% 50u64) { return E_PROTOCOL }'
mutant "touching received ranges stay apart" recovery.clvr 'if (k +% 1u64 < n && rangeAbove(get(rs, at +% 3u64), pn)) {' 'if (false) {'
mutant "Huffman padding may be any bits" huffman.clvr 'if (nb <= 7 && (acc & ones) == ones) { return o }' 'if (nb <= 7) { return o }'
mutant "static index 99 is taken" h3_qpack.clvr 'if (i >= 99u64) { return E_QPACK }
      p = q
      nl' 'if (i >= 100u64) { return E_QPACK }
      p = q
      nl'
mutant "a dynamic reference reads the static table" h3_qpack.clvr 'if ((c & 0x40u64) == 0u64) { return E_QPACK_DYNAMIC }' ''
mutant "SETTINGS may repeat" h3_qpack.clvr 'if (x < out.len && out[x] == id) { return E_H3_SETTINGS }' ''
mutant "bytes after a GOAWAY's identifier are taken" h3_qpack.clvr '} else if (q != e) { return E_H3_FRAME }' '}'
exit $bad
