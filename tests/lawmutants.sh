#!/usr/bin/env bash
# Do the laws pin the functions down? Plants one bug at a time in a copy of src/ and requires
# `clever prove src/laws.clvr` to fail. (`clever spec-mutate` only samples random inputs, which rarely
# meet a guard such as `phase < 3`; this asks the prover.) REFUTED or UNNOTICED per bug.
set -uo pipefail
cd "$(dirname "$0")/.."
W=out/lawmut; mkdir -p $W/src $W/cache
bad=0
m() {  # FILE FROM TO
  rm -f out/lawmut/src/*.clvr; cp src/* $W/src/
  python3 -I - "$W/src/$1" "$2" "$3" <<'P' || { echo "STALE     $1: $2"; bad=1; return; }
import sys
p, a, b = sys.argv[1:]
t = open(p).read()
if t.count(a) < 1: sys.exit(1)
open(p, "w").write(t.replace(a, b, 1))
P
  timeout 280 tools/clever.sh prove $W/src/laws.clvr -o $W/p.json --cache out/prove-cache > $W/log 2>&1
  n=$(grep -c '^FAILED' $W/log); k=$(grep -c '^proven' $W/log)
  if [[ $n -gt 0 ]]; then echo "REFUTED   $1: $2 -> $3 ($n laws, first $(grep -m1 '^FAILED' $W/log | awk '{print $2}'))"
  elif [[ $k == 0 ]]; then echo "INVALID   $1: $2 -> $3: $(head -1 $W/log)"; bad=1
  else echo "UNNOTICED $1: $2 -> $3"; bad=1; fi
}
m kex.clvr 'phase == PH_DH && msg == dh' 'phase == PH_DH && msg >= 30u64'
m aes.clvr '(0x11Bu32 & (0u32 -% (c >> 7)))' '(0x11Au32 & (0u32 -% (c >> 7)))'
m kex.clvr 'phase == PH_NEWKEYS && msg == MSG_NEWKEYS' 'msg == MSG_NEWKEYS'
m kex.clvr 'phase == PH_KEXINIT && msg == MSG_KEXINIT' 'phase <= PH_DH && msg == MSG_KEXINIT'
m kex.clvr '&& !initial && msg >= 1u64' '&& msg >= 1u64'
m kex.clvr 'msg == 0u64 || (msg > MSG_KEXINIT && msg < 50u64)' 'msg == 0u64'
m kex.clvr 'if (phase == PH_OPEN) {' 'if (phase >= PH_OPEN) {'
m kex.clvr 'if (msg == MSG_NEWKEYS) { 0u64 }' 'if (msg == MSG_NEWKEYS) { 1u64 }'
m kex.clvr 'if (msg == MSG_NEWKEYS) { 0u64 } else { seq +% 1u64 }' 'seq +% 1u64'
m kex.clvr 'seq < 0xFFFFFFFFu64' 'seq <= 0xFFFFFFFFu64'
m kex.clvr '(msg < MSG_KEXINIT || msg >= 50u64) &&' ''
m kex.clvr '(!initial && (phase == PH_DH' '((phase == PH_DH'
m wire.clvr '4u64 +% ((0u64' '3u64 +% ((0u64'
m wire.clvr 'if (5u64 +% n +% p < 16u64)' 'if (5u64 +% n +% p < 12u64)'
m wire.clvr '(n +% 5u64 +% hdr)) & (block' '(n +% 5u64)) & (block'
m wire.clvr 'n >= 6u64 && n <= MAX_PACKET' 'n <= MAX_PACKET'
m wire.clvr '&& ((n +% hdr) & (block -% 1u64)) == 0u64' ''
m wire.clvr 'p >= 4u64 && p < 256u64' 'p >= 3u64 && p < 256u64'
m wire.clvr 'n >= 6u64 && p <= n -% 2u64' 'p <= n -% 1u64'
m wire.clvr 'n <= end -% at -% 4u64' 'n <= end -% at'
m wire.clvr 'else if (n == 1u64) { b0 != 0u64 }' 'else if (n == 1u64) { true }'
m wire.clvr '!(b0 == 0u64 && b1 < 128u64)' '!(b0 == 0u64 && b1 < 127u64)'
m wire.clvr 'else if (x < 0x8000u64) { 2u64 }' 'else if (x < 0x10000u64) { 2u64 }'
m wire.clvr 'm != 0u64 && top >= 128u64' 'top >= 128u64'
m auth_chan.clvr 'n <= WIN_MAX -% w) { w +% n }' 'n <= WIN_MAX) { w +% n }'
m auth_chan.clvr 'n <= w && n <= max && w <= WIN_MAX' 'n <= max && w <= WIN_MAX'
m auth_chan.clvr 'n <= w && n <= max && w <= WIN_MAX' 'n <= w && w <= WIN_MAX'
m auth_chan.clvr 'if (a < max) { a } else { max }' 'a'
m auth_chan.clvr 'inRange(c, 48u32, 57u32)' 'inRange(c, 48u32, 58u32)'
m kex.clvr 'seq < 0xFFFFFFFFu64' 'seq < 0xFFFFFFFEu64'
m auth_chan.clvr '(id & 15u64) *% 8u64' '(id & 14u64) *% 8u64'
m auth_chan.clvr '(id & 15u64) *% 8u64' '(id & 15u64) *% 7u64'
m auth_chan.clvr '+% (f & 7u64)' '+% (f & 6u64)'
m cipher.clvr '(x >> 24) | ((x >> 8) & 0xff00u32) | ((x << 8) & 0xff0000u32) | (x << 24)' '(x >> 24) | ((x >> 8) & 0xff00u32) | ((x << 8) & 0xff0000u32) | (x << 25)'
exit $bad
