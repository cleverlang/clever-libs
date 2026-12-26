#!/usr/bin/env bash
# Run from the package root after bench/rust/build.sh out/rust.
set -euo pipefail
O=${OSSL_PREFIX:-/opt/homebrew/opt/openssl@4}
B=out/benchrun
mkdir -p "$B" bench/results
[[ -f out/dist/clever_tls13.c ]] || tools/dist.sh out/dist > /dev/null
cp include/clever_tls13.h "$B/tls13.h"
for suite in aes chacha; do
  src=out/dist/clever_tls13.c
  if [[ $suite == chacha ]]; then
    # Change only negotiation in a disposable copy. CLEVER_NO_HW would also
    # disable unrelated CPU instructions. Check the result in both workloads.
    sed -E 's/= clv_f[0-9]+_aesHardware(_hw)?\(\);/= false;/' "$src" > "$B/chacha.c"
    src="$B/chacha.c"
  fi
  clang -O3 -mcpu=native -w -I "$B" -I tests/c -I bench/c -I bench/rust -I "$O/include" \
    bench/c/bench.c bench/c/ossl.c "$src" out/rust/librustls_shim.a -L"$O/lib" -lssl -lcrypto \
    -Wl,-rpath,"$O/lib" -o "$B/$suite"
  {
    echo "# $(date -u +%Y-%m-%dT%H:%M:%SZ) $("$O/bin/openssl" version); rustls 0.23.46 (aws-lc-rs 1.19.0)"
    echo "# input $(shasum -a 256 out/dist/clever_tls13.c)"
    BENCH_SUITE=$suite "$B/$suite" "${1:-15}" "${2:-150}" tests/certs all
  } | tee "bench/results/$suite.txt"
done
