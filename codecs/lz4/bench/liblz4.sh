#!/usr/bin/env bash
# liblz4 1.11.1 for bench/, built from its release source with -O3 -mcpu=native (the
# Homebrew library is the same version built generically; tests/ use that one).
#   bench/liblz4.sh OUTDIR      writes OUTDIR/liblz4.a and OUTDIR/include/lz4*.h
# The source archive is fetched once into OUTDIR and checked against its SHA-256.
set -euo pipefail
out=$1
ver=1.11.1
sha=683fed08a844ad012196381e40badf80c0bbe4962959761416d41c9e67d77ec7
url=https://github.com/lz4/lz4/archive/refs/tags/v$ver.tar.gz
flags="-O3 -mcpu=native"
mkdir -p "$out"
stamp="$out/liblz4.stamp"
if [[ -f $out/liblz4.a && -f $stamp && $(cat "$stamp") == "$ver $sha $flags" ]]; then
  echo "liblz4 $ver ($flags): $out/liblz4.a"
  exit 0
fi
tgz="$out/lz4-$ver.tar.gz"
[[ -f $tgz ]] || curl -sSfL -o "$tgz" "$url"
echo "$sha  $tgz" | shasum -a 256 -c --status || { echo "liblz4.sh: $tgz does not have the pinned SHA-256" >&2; exit 1; }
rm -rf "$out/lz4-$ver" "$out/obj"
tar -xzf "$tgz" -C "$out"
lib="$out/lz4-$ver/lib"
mkdir -p "$out/obj" "$out/include"
for f in lz4 lz4hc lz4frame xxhash; do
  # shellcheck disable=SC2086
  clang $flags -c "$lib/$f.c" -o "$out/obj/$f.o"
done
rm -f "$out/liblz4.a"
ar rcs "$out/liblz4.a" "$out"/obj/*.o
cp "$lib"/lz4.h "$lib"/lz4hc.h "$lib"/lz4frame.h "$out/include/"
echo "$ver $sha $flags" > "$stamp"
echo "liblz4 $ver ($flags): $out/liblz4.a"
