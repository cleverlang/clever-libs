#!/usr/bin/env bash
# tests/c/pair.c on the clever_wg.c of a directory: tests/pair.sh DIR OUT [CFLAGS..]
set -euo pipefail
dir=$1; out=$2; shift 2
f=$(grep -oE 'clv_f[0-9]+_wg__x25519Pair' "$dir/clever_wg.c" | sort -u)
[[ $f =~ ^clv_f[0-9]+_wg__x25519Pair$ ]] || { echo "x25519Pair not found in $dir/clever_wg.c"; exit 1; }
clang "$@" -w -DPAIR="$f" -I"$dir" "$(dirname "$0")/c/pair.c" -o "$out"
"$out"
