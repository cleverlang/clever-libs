#!/usr/bin/env bash
# Builds the Blood side of the benchmark, a shared library with two functions (their
# prototypes in the generated blood_bench_gen.h), from Blood's own std and pkg/tls
# (unmodified) staged beside this package.
#   BLOOD_BIN=.../blood BLOOD_SRC=.../blood-checkout bench/blood/build.sh OUTDIR
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
[[ $# -eq 1 && -n ${BLOOD_BIN:-} && -d ${BLOOD_SRC:-}/pkg/tls ]] || { echo "usage: BLOOD_BIN=.. BLOOD_SRC=.. $0 OUTDIR" >&2; exit 2; }
mkdir -p "$1"; out=$(cd "$1" && pwd); w=$out/ws
mkdir -p "$w/pkg/tls_bench"
[[ -d $w/std ]] || cp -R "$BLOOD_SRC/std" "$w/std"
for p in tls verify; do [[ -d $w/pkg/$p ]] || cp -R "$BLOOD_SRC/pkg/$p" "$w/pkg/$p"; done
cp "$here"/{package,tls_bench}.blood "$w/pkg/tls_bench/"
echo 'Workspace { members: ["std", "pkg/tls", "pkg/verify", "pkg/tls_bench"] }' > "$w/workspace.blood"
cd "$w"
ext=so; [[ $(uname) == Darwin ]] && ext=dylib
"$BLOOD_BIN" build pkg/tls_bench --emit cdylib --release --lto full --emit-header "$out/blood_bench_gen.h" -o "$out/libblood_bench.$ext"
echo "built $out/libblood_bench.$ext"
