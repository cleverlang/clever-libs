#!/usr/bin/env bash
# ngtcp2 1.26.0 (with its OpenSSL 3.5 crypto helper) and nghttp3 1.19.0 from source
# (tools/fetch_refs.sh ngtcp2), static, -O3 -mcpu=native -DNDEBUG, into out/ngtcp2 and out/nghttp3.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
ossl=${OPENSSL_ROOT:-/opt/homebrew/opt/openssl@3}
common=(-G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_C_FLAGS_RELEASE=-O3 -mcpu=native -DNDEBUG" -DENABLE_STATIC_LIB=ON -DENABLE_SHARED_LIB=OFF -DENABLE_LIB_ONLY=ON -DBUILD_TESTING=OFF)
cmake -S "$root/out/ref/nghttp3" -B "$root/out/nghttp3" "${common[@]}"
ninja -C "$root/out/nghttp3"
cmake -S "$root/out/ref/ngtcp2" -B "$root/out/ngtcp2" "${common[@]}" -DENABLE_OPENSSL=ON -DOPENSSL_ROOT_DIR="$ossl"
ninja -C "$root/out/ngtcp2"
