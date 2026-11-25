#!/usr/bin/env bash
# The benchmark (BENCHMARKS.md): clever-ssh (dist/clever_ssh.c, its own object, clang -O3
# -mcpu=native), russh 0.65.4 (--release, -C target-cpu=native, fat LTO, aws-lc-rs) and OpenSSH
# 10.6p2 (its libssh.a, OpenSSL 4.1.0) in one process, alternating, under the heavy-command lock.
# Raw log: bench/results/native.txt (an existing log is kept as native-<its date>.txt: every
# recorded run stays); BENCHMARKS.md is made from the log.
#   bench/run.sh [ROUNDS] [MS]
set -euo pipefail
cd "$(dirname "$0")/.."
rounds=${1:-15}; ms=${2:-100}
B=out/benchrun
mkdir -p "$B" bench/results
tools/dist.sh "$B/dist" > /dev/null 2>&1
cmp -s "$B/dist/clever_ssh.c" dist/clever_ssh.c || { echo "dist/ is not current: run tools/dist.sh" >&2; exit 1; }
tools/heavy.sh bench/rust/build.sh out/rust > "$B/rust.log" 2>&1
bench/openssh/build.sh out/ossh > "$B/ossh.log" 2>&1
bench/c/link.sh "$B/bench"
[[ -f $B/key ]] || ssh-keygen -q -t ed25519 -N '' -C 'bench key' -f "$B/key"
log=bench/results/native.txt
[[ -f $log ]] && mv "$log" "bench/results/native-$(sed -n 's/^# date: //p' "$log" | tr -d ':').txt"
cat > "$B/inner.sh" <<I
set -e
echo "# date: \$(date -u +%Y-%m-%dT%H:%M:%SZ)"
echo "# machine: \$(sysctl -n machdep.cpu.brand_string), macOS \$(sw_vers -productVersion), \$(sysctl -n hw.ncpu) cores"
echo "# commit: $(git rev-parse --short HEAD)$([[ -n $(git status --porcelain -- src dist bench/c bench/rust bench/openssh) ]] && echo ' (modified)' || true); dist/clever_ssh.c sha256 $(shasum -a 256 dist/clever_ssh.c | cut -c1-16)"
echo "# clever-ssh: $(clang --version | head -1), -O3 -mcpu=native, a separate object"
echo "# russh 0.65.4 (crates.io): $(rustc --version), --release, -C target-cpu=native, lto=fat, codegen-units=1, aws-lc-rs backend"
echo "# OpenSSH 10.6p2 libssh.a: configure CFLAGS='-O3 -mcpu=native' plus its default hardening flags; $(/opt/homebrew/opt/openssl@4/bin/openssl version | cut -d'(' -f1)"
echo "# rounds: $rounds of about $ms ms per row and implementation, order rotated each round"
echo "# load average at start: \$(sysctl -n vm.loadavg)"
# was another repository's heavy job (read-only: its lock) running at any time during the measurement?
( n=0; b=0; while sleep 2; do n=\$((n + 1)); for l in "$PWD/../cleverlang/.git/clever-heavy.lock" /tmp/clever-heavy.lock; do
    p=\$(cat "\$l/pid" 2>/dev/null || true); [[ -n \$p ]] && kill -0 "\$p" 2>/dev/null && b=\$((b + 1)); done; echo "\$b of \$n" > "$B/foreign"; done ) & w=\$!
echo "0 of 0" > "$B/foreign"
"$B/bench" $rounds $ms "$B/key"
kill \$w 2>/dev/null || true
echo "# load average at end: \$(sysctl -n vm.loadavg)"
echo "# samples (every 2 s) that saw another repository's heavy job: \$(cat "$B/foreign")"
I
tools/heavy.sh bash "$B/inner.sh" > "$log.tmp"
mv "$log.tmp" "$log"
bench/make_md.sh
