#!/usr/bin/env bash
# Build the two in-memory interop peers against the generated C in DIR.
set -euo pipefail
cd "$(dirname "$0")/.."
D=${1:-out/test}
O=${OSSL_PREFIX:-/opt/homebrew/opt/openssl@4}
RUSTFLAGS="-C target-cpu=native" cargo build --manifest-path bench/rust/Cargo.toml \
  --offline --locked --release --bin tls_pipe
flags=(-O2)
if [[ ${SANITIZE:-0} == 1 ]]; then
  flags=(-O1 -fsanitize=address,undefined -fno-sanitize-recover=all)
fi
clang "${flags[@]}" -w -I "$D" -I "$O/include" tests/c/sessions.c "$D/tls13.c" \
  -L"$O/lib" -Wl,-rpath,"$O/lib" -lssl -lcrypto -o "$D/sessions"
"$D/sessions"
