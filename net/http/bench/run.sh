#!/usr/bin/env bash
# The benchmarks of BENCHMARKS.md, under the host lock (tools/heavy.sh: nothing else heavy
# runs meanwhile).
#
#   bench/run.sh [ROUNDS [MS]]      default 15 rounds, 150 ms per implementation per round
#
#  native: bench/c/bench.c, every mode (req, resp, chunked, hpack-dec, hpack-enc) on
#          bench/corpus.py's inputs: out/dist/clever_http.c (the drop-in C file) against
#          picohttpparser and llhttp 9.4.4 built from source (tools/fetch_refs.sh), httparse
#          1.10.1 and h2 0.4.20 (bench/rust/build.sh), nghttp2 1.71.0 built from source
#          (bench/nghttp2.sh); all -O3 -mcpu=native / --release with target-cpu=native
#  wasm:   bench/wasm/bench.mjs, `clever wasm --direct` against `clever wasm` (LLVM) in Node
#          (--no-maglev)
#
# Writes out/bench/native.txt and out/bench/wasm.txt; bench/report.py makes the tables.
set -euo pipefail
cd "$(dirname "$0")/.."
rounds=${1:-15}
ms=${2:-150}
OUT=out/bench
mkdir -p "$OUT"
export CLEVER_TV=strict
C=out/corpus
python3 -I bench/corpus.py "$C" > /dev/null
tools/fetch_refs.sh > /dev/null
bench/rust/build.sh out/rust > /dev/null
bench/nghttp2.sh out/nghttp2 > /dev/null
tools/dist.sh out/dist > /dev/null
LL=out/ref/llhttp
CF=(-O3 -mcpu=native -w)
clang "${CF[@]}" -I include -I out/ref -I "$LL/include" -I out/nghttp2/include bench/c/bench.c out/dist/clever_http.c \
  out/ref/picohttpparser.c "$LL/src/llhttp.c" "$LL/src/api.c" "$LL/src/http.c" out/rust/refshim.o out/nghttp2/libnghttp2.a -o "$OUT/bench"
tools/clever.sh wasm src/api.clvr --require-noabort -o "$OUT/http.llvm.wasm" > /dev/null
cp out/dist/clever_http.wasm "$OUT/http.direct.wasm"
{
  echo "# bench/run.sh $rounds rounds, $ms ms; $(date -u +%Y-%m-%dT%H:%MZ); $(sysctl -n machdep.cpu.brand_string); $(clang --version | head -1)"
  lang=${CLEVERLANG:-../cleverlang}
  echo "# compiler: cleverlang $(git -C "$lang" rev-parse --short HEAD 2>/dev/null || echo '?'); out/dist/clever_http.c sha256 $(shasum -a 256 out/dist/clever_http.c | cut -c1-16)"
  tools/heavy.sh "$OUT/bench" req "$rounds" "$ms" $C/req-*.http
  tools/heavy.sh "$OUT/bench" resp "$rounds" "$ms" $C/resp-*.http
  tools/heavy.sh "$OUT/bench" chunked "$rounds" "$ms" $C/chunked-*.bin
  tools/heavy.sh "$OUT/bench" hpack-dec "$rounds" "$ms" $C/hpack-*.txt
  tools/heavy.sh "$OUT/bench" hpack-enc "$rounds" "$ms" $C/hpack-*.txt
} 2>&1 | grep -v '^heavy:' | tee "$OUT/native.txt"
{
  echo "# bench/wasm/bench.mjs $rounds rounds, $ms ms; node $(node --version) --no-maglev"
  tools/heavy.sh node --no-maglev bench/wasm/bench.mjs "$rounds" "$ms" "$OUT/http.llvm.wasm" "$OUT/http.direct.wasm" "$C"
} 2>&1 | grep -v '^heavy:' | tee "$OUT/wasm.txt"
