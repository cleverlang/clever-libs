#!/usr/bin/env bash
# C, Python and Rust hosts that call the C of tools/dist.sh through include/. (Node calls the wasm: tests/wasm.py.)
#   tests/ffi/run.sh OUTDIR DISTDIR
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$here/../..
out=$1
d=$2
mkdir -p "$out"
clang -std=c11 -O2 -Wall -Wextra -Werror -c "$d/clever_msgpack.c" -o "$out/msgpack.o"
clang -std=c11 -O2 -Wall -Wextra -Werror -I"$root/include" "$here/smoke.c" "$out/msgpack.o" -o "$out/smoke-c"
"$out/smoke-c"
clang -shared "$out/msgpack.o" -o "$out/libdist.dylib"
MSGPACK_LIB="$out/libdist.dylib" python3 "$here/smoke.py"
ar rcs "$out/libmsgpack_dist.a" "$out/msgpack.o"
cp "$here/smoke.rs" "$out/smoke.rs"
(cd "$root" && CLEVER_TV=strict clever rust src/api.clvr) > "$out/ffi.rs"
rustc --edition 2021 -A dead_code "$out/smoke.rs" -L "$out" -l static=msgpack_dist -o "$out/smoke-rs"
"$out/smoke-rs"
