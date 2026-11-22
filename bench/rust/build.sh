#!/usr/bin/env bash
# The lz4_flex references for bench/ and tests/: lz4_flex 0.14.2 built twice (its default
# safe mode, symbols lz4flex_*; its fastest mode without safe-decode and safe-encode,
# symbols lz4flexu_*), `--release` with `-C target-cpu=native`, each merged into one
# relocatable object that exports only its C entry points (both carry a copy of Rust's
# std, which would otherwise collide).
#   bench/rust/build.sh OUTDIR      writes OUTDIR/lz4flex.o and OUTDIR/lz4flexu.o
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=$1
mkdir -p "$out"
export RUSTFLAGS="-C target-cpu=native"
(cd "$here" && cargo build --release --quiet)
(cd "$here/unsafe" && cargo build --release --quiet)
for v in "lz4flex:$here/target/release/liblz4flex_shim.a" "lz4flexu:$here/unsafe/target/release/liblz4flexu_shim.a"; do
  name=${v%%:*}; lib=${v#*:}
  syms="$out/$name.syms"
  printf '_%s_compress\n_%s_decompress\n_%s_frame_compress\n_%s_frame_decompress\n' "$name" "$name" "$name" "$name" > "$syms"
  clang -r -nostdlib -Wl,-all_load -Wl,-exported_symbols_list,"$syms" "$lib" -o "$out/$name.o"
done
echo "lz4_flex $(grep -m1 '^lz4_flex' "$here/Cargo.toml" | sed 's/.*"=\([0-9.]*\)".*/\1/'): $out/lz4flex.o $out/lz4flexu.o"
