#!/usr/bin/env bash
# A/B by instructions and cycles: BASE.c (an earlier `clever c` output) vs src/ as it is now
# vs libjpeg-turbo (bench/c/cyclebench.c).
#   bench/ab.sh BASE.c dec|enc|both [ROUNDS] [MS] [FILE...]
set -euo pipefail
cd "$(dirname "$0")/.."
base=$1; mode=$2; rounds=${3:-6}; ms=${4:-15}; shift $(( $# < 4 ? $# : 4 ))
T=${LJT:-out/third_party}; o=out/b
mkdir -p $o
CLEVER_TV=strict tools/clever.sh c src/api.clvr --require-noabort -o $o/now.c > /dev/null
tools/clever.sh header src/api.clvr -o $o/clever_jpeg.h
F=(-O3 -mcpu=native -w -I $o -I "$T/ljt-build" -I "$T/ljt-src/src")
R=(); for s in is_error error_code info decode_ws_size decode encode_ws_size encode_bound encode; do R+=("-Dclever_jpeg_$s=base_jpeg_$s"); done
clang "${F[@]}" "${R[@]}" -c "$base" -o $o/base.o & p=$!
clang "${F[@]}" -c $o/now.c -o $o/now.o
wait $p
clang "${F[@]}" bench/c/cyclebench.c $o/base.o $o/now.o "$T/ljt-build/libjpeg.a" -lm -o $o/cyclebench
files=("$@"); [[ ${#files[@]} == 0 ]] && files=($o/corpus/*.jpg)
[[ $mode == both ]] && modes=(dec enc) || modes=("$mode")
for m in "${modes[@]}"; do $o/cyclebench "$m" "$rounds" "$ms" "${files[@]}"; done
