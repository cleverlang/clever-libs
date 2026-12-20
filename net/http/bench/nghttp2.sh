#!/usr/bin/env bash
# nghttp2 1.71.0's library from its release tarball, built -O3 -mcpu=native like everything
# else in the benchmarks (Homebrew's build is the gate's reference; the benchmark compiles its
# own so that no reference is slower for its flags), into OUTDIR/libnghttp2.a and
# OUTDIR/include.
#   bench/nghttp2.sh OUTDIR
set -euo pipefail
cd "$(dirname "$0")/.."
out=$1
[[ -f $out/libnghttp2.a ]] && exit 0
mkdir -p "$out/src" "$out/include"
[[ -s $out/nghttp2.tgz ]] || curl -sSfL -o "$out/nghttp2.tgz" https://github.com/nghttp2/nghttp2/releases/download/v1.71.0/nghttp2-1.71.0.tar.gz
echo "0cdd35ecec77919b4b7b245f87fe8d2216e3d62da854eb0838c594ff058042fc  $out/nghttp2.tgz" | shasum -a 256 -c - > /dev/null
tar -xzf "$out/nghttp2.tgz" -C "$out/src" --strip-components 1
cp -R "$out/src/lib/includes/nghttp2" "$out/include/"
objs=()
for f in "$out"/src/lib/*.c; do
  o="$out/$(basename "$f" .c).o"
  clang -O3 -mcpu=native -w -DNDEBUG -DHAVE_NETINET_IN_H -DHAVE_ARPA_INET_H -DBUILDING_NGHTTP2 \
    -I "$out/src/lib" -I "$out/src/lib/includes" -c "$f" -o "$o"
  objs+=("$o")
done
ar rcs "$out/libnghttp2.a" "${objs[@]}"
echo "nghttp2 1.71.0 from source: $out/libnghttp2.a"
