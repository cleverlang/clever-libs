#!/usr/bin/env bash
# The benchmark binary, from out/dist/clever_quic.c, out/rust/libquicrust.a and out/{ngtcp2,nghttp3}.
# ngtcp2, nghttp3 and OpenSSL are in a dynamic library that exports only the ng_ functions:
# OpenSSL's symbols and BoringSSL's (in quiche) clash.
#   bench/build.sh OUTBIN
set -euo pipefail
cd "$(dirname "$0")/.."
O=${OPENSSL_ROOT:-/opt/homebrew/opt/openssl@3}
out=$1; d=$(dirname "$out"); mkdir -p "$d"
R=out/ref
clang -O3 -mcpu=native -w -DNDEBUG -DNGTCP2_STATICLIB -DNGHTTP3_STATICLIB -I$R/ngtcp2/lib -I$R/ngtcp2/lib/includes \
  -Iout/ngtcp2/lib/includes -I$R/ngtcp2/crypto -I$R/ngtcp2/crypto/includes -I$R/nghttp3/lib/includes \
  -Iout/nghttp3/lib/includes -I$O/include -c bench/c/ng.c -o "$d/ng.o"
printf '_ng_*\n_ngb_*\n' > "$d/ng.exp"
clang -dynamiclib -o "$d/libng.dylib" -install_name "$(cd "$d" && pwd)/libng.dylib" -Wl,-exported_symbols_list,"$d/ng.exp" "$d/ng.o" \
  out/ngtcp2/crypto/ossl/libngtcp2_crypto_ossl.a out/ngtcp2/lib/libngtcp2.a out/nghttp3/lib/libnghttp3.a $O/lib/libssl.a $O/lib/libcrypto.a
clang -O3 -mcpu=native -w -Iinclude -c out/dist/clever_quic.c -o "$d/cq.o"
clang -O3 -mcpu=native -w -Iinclude bench/c/bench.c "$d/cq.o" out/rust/libquicrust.a "$d/libng.dylib" -lc++ \
  -framework Security -framework CoreFoundation -o "$out"
