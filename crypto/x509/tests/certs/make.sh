#!/usr/bin/env bash
# The fixed test and benchmark chains: for each of ed25519, p256, rsa2048 a root CA, an
# intermediate CA and a TLS server certificate for example.com (and www.example.com),
# shaped as WebPKI certificates are (critical basicConstraints, keyUsage, SKI/AKI,
# extKeyUsage serverAuth in the leaf), valid 2025-01-01 .. 2035-01-01. Writes
# ALG-root.der, ALG-int.der, ALG-leaf.der and ALG-chain.der (leaf || intermediate).
# Committed: rerunning gives new keys, so only rerun on purpose.
#   tests/certs/make.sh [OPENSSL]
set -euo pipefail
cd "$(dirname "$0")"
O=${1:-/opt/homebrew/bin/openssl}
NB=20250101000000Z; NA=20350101000000Z
cat > ext.cnf <<'CNF'
[root]
basicConstraints = critical, CA:TRUE
keyUsage = critical, keyCertSign, cRLSign
subjectKeyIdentifier = hash
[int]
basicConstraints = critical, CA:TRUE, pathlen:0
keyUsage = critical, keyCertSign, cRLSign
subjectKeyIdentifier = hash
authorityKeyIdentifier = keyid:always
extendedKeyUsage = serverAuth, clientAuth
[leaf]
basicConstraints = critical, CA:FALSE
keyUsage = critical, digitalSignature
extendedKeyUsage = serverAuth
subjectKeyIdentifier = hash
authorityKeyIdentifier = keyid:always
subjectAltName = DNS:example.com, DNS:www.example.com
CNF
for alg in ed25519 p256 rsa2048; do
  case $alg in
    ed25519) kp=(-algorithm ED25519); md=() ;;
    p256) kp=(-algorithm EC -pkeyopt ec_paramgen_curve:P-256); md=(-sha256) ;;
    rsa2048) kp=(-algorithm RSA -pkeyopt rsa_keygen_bits:2048); md=(-sha256) ;;
  esac
  for r in root int leaf; do $O genpkey "${kp[@]}" -out $alg-$r.key 2>/dev/null; done
  $O req -new -key $alg-root.key -subj "/C=US/O=Clever Test/CN=Clever Test Root $alg" -out root.csr
  $O x509 -req -in root.csr -key $alg-root.key ${md[@]+"${md[@]}"} -not_before $NB -not_after $NA \
    -extfile ext.cnf -extensions root -set_serial 0x1001 -outform DER -out $alg-root.der
  $O req -new -key $alg-int.key -subj "/C=US/O=Clever Test/CN=Clever Test Intermediate $alg" -out int.csr
  $O x509 -req -in int.csr -CA $alg-root.der -CAform DER -CAkey $alg-root.key ${md[@]+"${md[@]}"} -not_before $NB \
    -not_after $NA -extfile ext.cnf -extensions int -set_serial 0x2002 -outform DER -out $alg-int.der
  $O req -new -key $alg-leaf.key -subj "/CN=example.com" -out leaf.csr
  $O x509 -req -in leaf.csr -CA $alg-int.der -CAform DER -CAkey $alg-int.key ${md[@]+"${md[@]}"} -not_before $NB \
    -not_after $NA -extfile ext.cnf -extensions leaf -set_serial 0x3003 -outform DER -out $alg-leaf.der
  cat $alg-leaf.der $alg-int.der > $alg-chain.der
  rm -f root.csr int.csr leaf.csr $alg-*.key
done
rm -f ext.cnf
ls -l *.der | awk '{print $5, $9}'
