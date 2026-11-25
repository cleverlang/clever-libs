#!/usr/bin/env bash
# Live interop over loopback TCP, every payload byte compared:
#   1. Clever's client with OpenSSH's sshd, and OpenSSH's ssh with Clever's server
#   2. Clever's client with russh 0.65.4's server, and russh's client with Clever's server
#   for mlkem768x25519-sha256 and curve25519-sha256, chacha20-poly1305 and aes128-gcm, with key
#   re-exchanges; OpenSSH reads key files Clever's way round too (ssh-keygen made all of them).
#   3. a Terrapin attacker between real peers (tests/terrapin.py): refused
# Throwaway keys and all files under out/; ssh and sshd never read or write anything in ~/.ssh.
#   tests/interop.sh PEER RUSSH_PEER
set -euo pipefail
cd "$(dirname "$0")/.."
peer=$(cd "$(dirname "$1")" && pwd)/$(basename "$1"); russh=$(cd "$(dirname "$2")" && pwd)/$(basename "$2")
base=${INTEROP_PORT:-22600}; port=$base
d=$PWD/out/test/interop; mkdir -p "$d"; cd "$d"
rm -f hk hk.pub uk uk.pub bad bad.pub kh ./*.log
fail() { echo "FAIL: $*" >&2; tail -5 ./*.log >&2 || true; exit 1; }
pids=()
cleanup() { for p in "${pids[@]:-}"; do [[ -n $p ]] && kill "$p" 2>/dev/null || true; done; }
trap cleanup EXIT
ssh-keygen -q -t ed25519 -N '' -C 'host key' -f hk
ssh-keygen -q -t ed25519 -N '' -C 'user key' -f uk
ssh-keygen -q -t ed25519 -N '' -C 'not authorized' -f bad
cp uk.pub ak; chmod 600 ak uk hk bad
head -c 1500000 /dev/urandom > blob
runs=0; bytes=0
wait_port() { for _ in $(seq 100); do (exec 3<>"/dev/tcp/127.0.0.1/$1") 2>/dev/null && return 0; sleep 0.05; done; fail "port $1"; }
M=mlkem768x25519-sha256; X=curve25519-sha256; L=curve25519-sha256@libssh.org; C=chacha20-poly1305@openssh.com; G=aes128-gcm@openssh.com

echo "   OpenSSH: $(ssh -V 2>&1), $(/usr/sbin/sshd -V 2>&1 | head -1)"
# 1a. sshd (unprivileged, loopback, its own config, host key and authorized keys)
for combo in "$M $C" "$M $G" "$X $C" "$X $G" "$L $C"; do
  read -r kex cip <<< "$combo"; port=$((port + 1))
  cat > sshd_config <<C2
Port $port
ListenAddress 127.0.0.1
HostKey $d/hk
AuthorizedKeysFile $d/ak
PidFile none
UsePAM no
StrictModes no
PasswordAuthentication no
KbdInteractiveAuthentication no
KexAlgorithms $kex
Ciphers $cip
C2
  /usr/sbin/sshd -D -e -f "$d/sshd_config" 2> sshd.log & sp=$!; pids+=($sp)
  wait_port $port
  out=$("$peer" client $port uk "$USER" hk 'echo clever; exit 0' 2> cl.log) || fail "client to sshd ($combo)"
  [[ $out == clever ]] || fail "sshd output: $out"
  grep -q "kex $kex c2s $cip s2c $cip" cl.log || fail "not negotiated: $combo"
  "$peer" echo $port uk "$USER" hk cat 1500000 2 2> cl.log || fail "echo through sshd ($combo)"
  if "$peer" client $port bad "$USER" hk true > /dev/null 2> cl.log; then fail "sshd let a wrong key in"; fi
  kill $sp 2>/dev/null || true; wait $sp 2>/dev/null || true
  runs=$((runs + 2)); bytes=$((bytes + 3000000))
done
# 1b. ssh
opt=(-F none -o IdentityAgent=none -o IdentitiesOnly=yes -o UserKnownHostsFile="$d/kh" -o GlobalKnownHostsFile=/dev/null -o StrictHostKeyChecking=yes -o UpdateHostKeys=no -o LogLevel=ERROR -i "$d/uk")
for combo in "$M $C" "$M $G" "$X $C" "$X $G" "$L $C"; do
  read -r kex cip <<< "$combo"; port=$((port + 1))
  printf '[127.0.0.1]:%s %s\n' $port "$(cut -d' ' -f1,2 hk.pub)" > kh
  "$peer" server $port hk uk 4 2> srv.log & sp=$!; pids+=($sp)
  wait_port $port || true                       # (the probe is the first of the four connections)
  o2=("${opt[@]}" -p $port -o KexAlgorithms=$kex -o Ciphers=$cip)
  [[ $(ssh "${o2[@]}" 127.0.0.1 hello there) == "clever-ssh: hello there" ]] || fail "ssh to the server ($combo)"
  ssh "${o2[@]}" -o RekeyLimit=400K 127.0.0.1 echo < blob > back || fail "ssh echo ($combo)"
  cmp -s blob back || fail "the echoed bytes differ ($combo)"
  if ssh "${opt[@]/$d\/uk/$d/bad}" -p $port -o KexAlgorithms=$kex 127.0.0.1 x > /dev/null 2>&1; then fail "a wrong key was let in"; fi
  wait $sp || fail "the server ($combo)"
  grep -q "kex $kex c2s $cip s2c $cip" srv.log || fail "not negotiated: $combo"
  runs=$((runs + 2)); bytes=$((bytes + 3000000))
done
echo "   OpenSSH: $runs sessions, $bytes payload bytes compared, both directions"
# 2. russh
r0=$runs; b0=$bytes
for combo in "$M $C" "$M $G" "$X $C" "$X $G" "$L $C"; do
  read -r kex cip <<< "$combo"
  for k in 0 2; do
    port=$((port + 1)); "$russh" server $port hk uk $kex $cip 2> rs.log & sp=$!; pids+=($sp); sleep 0.3
    "$peer" echo $port uk me hk echo 800000 $k 2> cl.log || fail "echo through russh ($combo)"
    wait $sp 2>/dev/null || true
    grep -q "kex $kex c2s $cip s2c $cip" cl.log && grep -q 'echoed 800000 bytes' rs.log || fail "russh server: $combo"
    port=$((port + 1)); "$peer" server $port hk uk 1 2> srv.log & sp=$!; pids+=($sp); sleep 0.2
    "$russh" client $port uk hk me 800000 $k $kex $cip 2> rc.log || fail "russh's client ($combo)"
    wait $sp || fail "the server with russh ($combo)"
    grep -q "kex $kex c2s $cip s2c $cip" srv.log && grep -q 'echo of 800000 bytes equal' rc.log || fail "russh client: $combo"
    runs=$((runs + 2)); bytes=$((bytes + 3200000))
  done
done
echo "   russh 0.65.4: $((runs - r0)) sessions, $((bytes - b0)) payload bytes compared, both directions"
# 3. Terrapin between real peers
"$peer" server $((port + 1)) hk uk 11 2> srv.log & sp=$!; pids+=($sp); sleep 0.2
cat > sshd_config <<C2
Port $((port + 2))
ListenAddress 127.0.0.1
HostKey $d/hk
AuthorizedKeysFile $d/ak
PidFile none
UsePAM no
StrictModes no
C2
/usr/sbin/sshd -D -e -f "$d/sshd_config" 2> sshd.log & pids+=($!)
wait_port $((port + 2))
python3 -I "$OLDPWD/tests/terrapin.py" "$peer" $((port + 1)) $((port + 2)) $((port + 3)) "$d" "$USER" || fail "terrapin"
