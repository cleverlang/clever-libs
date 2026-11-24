#!/usr/bin/env bash
# Fetches the external test suites into out/suites (git-ignored), pinned by commit:
#   x509-limbo   C2SP/x509-limbo: RFC 5280 / CABF / WebPKI path-validation cases, including
#                the Netflix BetterTLS name-constraint and pathbuilding suites
#   wycheproof   C2SP/wycheproof: signature verification vectors (RSA PKCS#1/PSS, ECDSA, EdDSA)
# They are data only: nothing from them is executed.
set -euo pipefail
cd "$(dirname "$0")/../.."
LIMBO_REV=b12423782a88abead01141fa6582254e3eb49e74
WYCHE_REV=65ca494727a52944c204441c860b039e6786b99b
mkdir -p out/suites
fetch() {  # name url rev
  local d=out/suites/$1
  if [[ ! -d $d/.git ]]; then git init -q "$d"; git -C "$d" remote add origin "$2"; fi
  if [[ $(git -C "$d" rev-parse HEAD 2>/dev/null || true) != "$3" ]]; then
    git -C "$d" fetch -q --depth 1 origin "$3"
    git -C "$d" -c advice.detachedHead=false checkout -q FETCH_HEAD
  fi
  echo "$1 at $(git -C "$d" rev-parse --short HEAD)"
}
fetch x509-limbo https://github.com/C2SP/x509-limbo "$LIMBO_REV"
fetch wycheproof https://github.com/C2SP/wycheproof "$WYCHE_REV"
