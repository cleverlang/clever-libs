#!/usr/bin/env bash
# deps/: what tests and benchmarks need that is not in git.
#   deps/simdutf   simdutf 9.4.0's single-header release (simdutf.cpp, simdutf.h,
#                  simdutf_c.h), checked against deps/simdutf/SHA256
#   deps/clever    the pinned compiler (tools/pin_compiler.sh)
# The Rust baselines (simdutf8 0.1.5, base64 0.22.1, base64-simd 0.8.0) come from cargo's
# registry, offline (bench/rust/Cargo.lock).
set -euo pipefail
cd "$(dirname "$0")/.."
d=deps/simdutf
if ! (cd $d && shasum -a 256 -c SHA256 > /dev/null 2>&1); then
  t=$(mktemp -d)
  curl -sSfL -o "$t/s.zip" https://github.com/simdutf/simdutf/releases/download/v9.4.0/singleheader.zip
  unzip -q -o "$t/s.zip" -d "$t/x"
  cp "$t/x/simdutf.cpp" "$t/x/simdutf.h" "$t/x/simdutf_c.h" $d/
  rm -rf "$t"
  (cd $d && shasum -a 256 -c SHA256)
fi
[[ -x deps/clever/clever ]] || tools/pin_compiler.sh
echo "deps: ok"
