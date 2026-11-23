#!/usr/bin/env bash
# The Rust references for bench/ and tests/: httparse 1.10.1 and h2 0.4.20's HPACK, built
# `--release` with `-C target-cpu=native` and merged into one relocatable object exporting
# only the C entry points of src/lib.rs.
#
# h2's hpack module is private (`mod hpack;` in its lib.rs, also with feature "unstable"), so
# this copies h2 0.4.20's src/hpack from the cargo registry into src/h2hpack/ and changes two
# things only: `crate::ext::Protocol` becomes the copy of h2's ext::Protocol in
# src/h2ext.rs, and the `impl From<DecoderError> for frame::Error` block (h2's frame layer)
# is dropped. The encoder, decoder, tables and Huffman code are h2's, unchanged.
#   bench/rust/build.sh OUTDIR      writes OUTDIR/refshim.o
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=$1
mkdir -p "$out"
(cd "$here" && cargo fetch --quiet)
h2=$(ls -d "$HOME"/.cargo/registry/src/*/h2-0.4.20 | head -1)
rm -rf "$here/src/h2hpack"
mkdir -p "$here/src/h2hpack"
cp -R "$h2/src/hpack/." "$here/src/h2hpack/"
rm -rf "$here/src/h2hpack/test"
python3 -I - "$here/src/h2hpack" <<'PY'
import sys, os, re
d = sys.argv[1]
for root, _, files in os.walk(d):
    for f in files:
        p = os.path.join(root, f)
        s = open(p).read()
        s = s.replace("crate::ext::Protocol", "crate::h2ext::Protocol")
        s = s.replace("crate::hpack::", "crate::h2hpack::")
        s = re.sub(r"impl From<DecoderError> for frame::Error \{.*?\n\}\n", "", s, flags=re.S)
        s = s.replace("#[cfg(test)]\nmod test;\n", "")
        s = s.replace("use crate::frame;\n", "")
        open(p, "w").write(s)
PY
export RUSTFLAGS="-C target-cpu=native"
(cd "$here" && cargo build --release --quiet 2>&1 | grep -v '^warning' | grep -E 'error|^ *-->' || true)
lib="$here/target/release/librefshim.a"
[[ -f $lib ]] || { echo "bench/rust/build.sh: build failed" >&2; exit 1; }
{ nm -gU "$lib" 2>/dev/null || true; } | awk '$2 == "T" && $3 ~ /^_(hp|h2)_/ {print $3}' | sort -u > "$out/refshim.syms"
clang -r -nostdlib -Wl,-all_load -Wl,-exported_symbols_list,"$out/refshim.syms" "$lib" -o "$out/refshim.o"
echo "httparse 1.10.1, h2 0.4.20 hpack: $out/refshim.o ($(wc -l < "$out/refshim.syms" | tr -d ' ') entry points)"
