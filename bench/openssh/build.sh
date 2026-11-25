#!/usr/bin/env bash
# OpenSSH 10.6p2 (portable, its SHA-256 pinned here) with its libssh.a, the library its ssh and sshd
# link, configured with OpenSSL 4.1.0 (Homebrew) and CFLAGS "-O3 -mcpu=native" on top of the
# hardening flags its configure adds; and bench/c/ossh.c on it: OUTDIR/ossh.o.
#   bench/openssh/build.sh OUTDIR
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$1"; dst=$(cd "$1" && pwd)
ossl=${OSSL_PREFIX:-/opt/homebrew/opt/openssl@4}
d="$root/out/openssh"; v=openssh-10.6p2
mkdir -p "$d"
[[ -f $d/$v.tar.gz ]] || curl -sSfL -o "$d/$v.tar.gz" "https://cdn.openbsd.org/pub/OpenBSD/OpenSSH/portable/$v.tar.gz"
[[ $(shasum -a 256 "$d/$v.tar.gz" | cut -d' ' -f1) == "$(cat "$root/bench/openssh/openssh.sha256")" ]] || { echo "$v.tar.gz: wrong checksum" >&2; exit 1; }
if [[ ! -f $d/$v/libssh.a ]]; then
  tar xzf "$d/$v.tar.gz" -C "$d"
  (cd "$d/$v" && ./configure --with-ssl-dir="$ossl" --prefix="$d/inst" CFLAGS="-O3 -mcpu=native" > configure.log 2>&1 && make -j8 libssh.a ssh > make.log 2>&1)
fi
clang -O3 -mcpu=native -w -I"$d/$v" -I"$d/$v/openbsd-compat" -I"$ossl/include" -c "$root/bench/c/ossh.c" -o "$dst/ossh.o"
