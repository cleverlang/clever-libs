#!/usr/bin/env bash
# The C references, from source, pinned and checked, into out/ref/:
#   picohttpparser   h2o/picohttpparser at commit dd573d8f (2026-10-27): picohttpparser.c, .h
#   llhttp 9.4.4     the release tarball (generated C: llhttp.c, api.c, http.c, llhttp.h)
# Rust references: bench/rust/build.sh (httparse 1.10.1, h2 0.4.20 through cargo). nghttp2
# (HPACK) is Homebrew's libnghttp2 (1.71.0). The only network step of the repository.
#   tools/fetch_refs.sh
set -euo pipefail
cd "$(dirname "$0")/.."
R=out/ref
mkdir -p "$R"
PICO=dd573d8fa9264c646a400e96ce9f07dea6f156e4
if [[ ! -f $R/picohttpparser.c ]]; then
  for f in picohttpparser.c picohttpparser.h; do
    curl -sSfL -o "$R/$f" "https://raw.githubusercontent.com/h2o/picohttpparser/$PICO/$f"
  done
fi
if [[ ! -f $R/llhttp/src/llhttp.c ]]; then
  curl -sSfL -o "$R/llhttp.tgz" https://github.com/nodejs/llhttp/archive/refs/tags/release/v9.4.4.tar.gz
  rm -rf "$R/llhttp" && mkdir -p "$R/llhttp" && tar -xzf "$R/llhttp.tgz" -C "$R/llhttp" --strip-components 1
fi
shasum -a 256 -c - <<SUMS
8aacb701e60a3a5c600f51845d9554463773eafed88f9c4f47472ed5dac6a942  $R/picohttpparser.c
1fc9074dd12418b2b91e55ef3a8279bccf8d3577b790dea6f2f908ab2a157f1c  $R/picohttpparser.h
5600adb1498f82a9c719b8eb19310021737388e0d92362a6d47be532710d3c96  $R/llhttp.tgz
SUMS
