#!/usr/bin/env bash
# Everything the gate and the benchmark need that is not in git:
#   deps/clever/clever   the pinned compiler (tools/pin_compiler.sh)
#   deps/venv            dnspython 2.8.0 and cryptography 46.0.3 (the independent signer and validator)
#   deps/src             ldns 1.9.2 and c-ares 1.34.9 tarballs, checked against deps/SHA256
# Homebrew packages: ldns, knot, gnutls, openssl@3, cmake, wabt; plus clang, node, cargo.
set -euo pipefail
cd "$(dirname "$0")/.."
[[ -x deps/clever/clever ]] || tools/pin_compiler.sh
if [[ ! -x deps/venv/bin/python ]]; then
  python3 -m venv deps/venv
  deps/venv/bin/pip install -q cryptography==46.0.3 dnspython==2.8.0
fi
mkdir -p deps/src
get() { [[ -f deps/src/$2 ]] || curl -fsSL -o "deps/src/$2" "$1"; }
get https://www.nlnetlabs.nl/downloads/ldns/ldns-1.9.2.tar.gz ldns-1.9.2.tar.gz
get https://github.com/c-ares/c-ares/releases/download/v1.34.9/c-ares-1.34.9.tar.gz c-ares-1.34.9.tar.gz
(cd deps/src && shasum -a 256 -c ../SHA256)
