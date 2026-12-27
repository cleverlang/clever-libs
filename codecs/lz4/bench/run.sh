#!/usr/bin/env bash
# The benchmarks of BENCHMARKS.md, under the host lock (tools/heavy.sh: nothing else heavy
# runs meanwhile).
#
#   bench/run.sh [ROUNDS [MS]]      default 15 rounds, 150 ms per implementation per round
#
#  native: bench/c/bench.c, every mode (dec, fast, hc, fdec, fenc), on the corpus at 64
#          KiB, 1 MiB, 4 MiB and 16 MiB: out/dist/clever_lz4.c (the drop-in C file) against
#          liblz4 1.11.1 from source (bench/liblz4.sh) and lz4_flex 0.14.2 in both modes
#          (bench/rust/build.sh), all -O3 / --release for this CPU
#  wasm:   bench/wasm/bench.mjs, `clever wasm --direct` against `clever wasm` in Node, on
#          the 64 KiB and 1 MiB inputs
#
# Writes out/bench/native.txt and out/bench/wasm.txt (each line: the median MB/s of each
# implementation and the medians of the per-round time ratios other / Clever).
set -euo pipefail
cd "$(dirname "$0")/.."
rounds=${1:-15}
ms=${2:-150}
OUT=out/bench
mkdir -p "$OUT"
export CLEVER_TV=strict

CORPUS=out/corpus
[[ -f $CORPUS/mixed-16m ]] || python3 -I bench/corpus.py "$CORPUS"
bench/liblz4.sh out/liblz4
bench/rust/build.sh out/rust
tools/dist.sh out/dist > /dev/null
clang -O3 -mcpu=native -w bench/c/bench.c out/dist/clever_lz4.c -I include -I out/liblz4/include -I bench/rust \
  out/liblz4/liblz4.a out/rust/lz4flex.o out/rust/lz4flexu.o -o "$OUT/bench"
tools/clever.sh wasm src/api.clvr --require-noabort -o "$OUT/lz4.llvm.wasm"
tools/clever.sh wasm src/api.clvr --require-noabort --direct -o "$OUT/lz4.direct.wasm"

files=()
for size in 64k 1m 4m 16m; do
  for kind in src json bin mixed; do
    [[ -f $CORPUS/$kind-$size ]] && files+=("$CORPUS/$kind-$size")
  done
done
{
  echo "# bench/run.sh $rounds rounds, $ms ms; $(date -u +%Y-%m-%dT%H:%MZ); $(sysctl -n machdep.cpu.brand_string)"
  lang=${CLEVERLANG:-../cleverlang}
  echo "# compiler: cleverlang $(git -C "$lang" rev-parse --short HEAD 2>/dev/null || echo '?'); out/dist/clever_lz4.c sha256 $(shasum -a 256 out/dist/clever_lz4.c | cut -c1-16)"
  for mode in dec fdec fast fenc hc; do
    tools/heavy.sh "$OUT/bench" "$mode" "$rounds" "$ms" "${files[@]}"
  done
} | tee "$OUT/native.txt"
{
  echo "# bench/wasm/bench.mjs $rounds rounds, $ms ms; node $(node --version) --no-maglev"
  tools/heavy.sh node --no-maglev bench/wasm/bench.mjs "$rounds" "$ms" "$OUT/lz4.llvm.wasm" "$OUT/lz4.direct.wasm" \
    $(printf '%s\n' "${files[@]}" | grep -E -- '-(64k|1m)$')
} | tee "$OUT/wasm.txt"
