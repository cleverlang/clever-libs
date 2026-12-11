#!/usr/bin/env bash
# The benchmarks of BENCHMARKS.md, in process, every round inside one hold of the host lock
# (tools/heavy.sh), started only once the 1-minute load average is below MAX_LOAD:
#   clever-regex (C, clang -O3 -mcpu=native), PCRE2 (Homebrew, interpreter and JIT),
#   Rust regex 1.13.2 (--release, -C target-cpu=native, LTO), and the count rows on
#   `clever wasm --direct` and `clever wasm` (LLVM) in Node.
# Rounds alternate the order of the C and Rust processes. Prints raw lines
#   round \t row \t engine \t matches \t checksum \t best_ns \t median_ns \t bytes \t status
# which bench/report.py turns into BENCHMARKS.md's tables.
#   [SUITES="bytes unicode pcre"] bench/run.sh [ROUNDS] [MS] [OUT] [ROW-PREFIX]
# (the pcre suite, bench/rows-pcre.tsv, runs clever-regex with flag 128 and PCRE2 only)
set -euo pipefail
cd "$(dirname "$0")/.."
ROUNDS=${1:-5}
MS=${2:-200}
OUT=${3:-out/bench}
PREFIX=${4:-}
if [[ -z ${BENCH_LOCKED:-} ]]; then
  mkdir -p "$OUT"
  python3 -I bench/corpus.py "$OUT/corpus" "${CLEVERLANG:-../cleverlang}" > "$OUT/corpus.sha256"
  CLEVER_TV=strict tools/clever.sh c src/api.clvr --require-noabort -o "$OUT/regex.c" > /dev/null
  tools/clever.sh header src/api.clvr -o "$OUT/clever_regex.h"
  CLEVER_TV=strict tools/clever.sh wasm src/api.clvr -o "$OUT/regex.llvm.wasm"
  CLEVER_TV=strict tools/clever.sh wasm src/api.clvr --direct -o "$OUT/regex.direct.wasm"
  clang -O3 -mcpu=native -w -I "$OUT" -I /opt/homebrew/include bench/c/bench.c "$OUT/regex.c" \
    -L /opt/homebrew/lib -lpcre2-8 -o "$OUT/bench_c"
  (cd bench/rust && cargo build --release -q)
  BENCH_LOCKED=1 HEAVY_MAX_LOAD=${MAX_LOAD:-6} exec tools/heavy.sh bench/run.sh "$ROUNDS" "$MS" "$OUT" "$PREFIX"
fi
echo "# host: $(sysctl -n machdep.cpu.brand_string), $(sysctl -n hw.ncpu) cores, macOS $(sw_vers -productVersion)"
echo "# clever-regex: $(git rev-parse --short HEAD), src tree $(git rev-parse --short HEAD:src)$(git diff --quiet HEAD -- src || echo ' (modified)')"
echo "# compiler: $(tools/clever.sh --version 2>/dev/null | head -1 || echo clever) $(shasum -a 256 "$(command -v clever || echo ../cleverlang/.lake/build/bin/clever)" 2>/dev/null | cut -c1-12)"
echo "# $(clang --version | head -1); $(rustc --version); regex 1.13.2; PCRE2 $(pcre2-config --version 2>/dev/null || echo '?'); node $(node --version)"
echo "# corpora:"; sed 's/^/#   /' "$OUT/corpus.sha256"
echo "# load before: $(sysctl -n vm.loadavg)"
# the suites: bytes (bench/rows.tsv) and Unicode (bench/rows-unicode.tsv, every engine with -u)
for r in $(seq 1 "$ROUNDS"); do
  for suite in ${SUITES:-bytes unicode pcre}; do
    rows=bench/rows.tsv; u=()
    [[ $suite == unicode ]] && { rows=bench/rows-unicode.tsv; u=(-u); }
    if [[ $suite == pcre ]]; then
      # (clever-regex in PCRE mode and PCRE2 only: Rust regex has no look-arounds)
      "$OUT/bench_c" -P bench/rows-pcre.tsv "$OUT/corpus" "$MS" clever,pcre2-jit,pcre2 "$PREFIX" | sed "s/^/$r\t/"
      continue
    fi
    if (( r % 2 == 1 )); then
      "$OUT/bench_c" ${u[@]+"${u[@]}"} "$rows" "$OUT/corpus" "$MS" clever,pcre2-jit,pcre2 "$PREFIX" | sed "s/^/$r\t/"
      bench/rust/target/release/rxbench ${u[@]+"${u[@]}"} "$rows" "$OUT/corpus" "$MS" "$PREFIX" | sed "s/^/$r\t/"
    else
      bench/rust/target/release/rxbench ${u[@]+"${u[@]}"} "$rows" "$OUT/corpus" "$MS" "$PREFIX" | sed "s/^/$r\t/"
      "$OUT/bench_c" ${u[@]+"${u[@]}"} "$rows" "$OUT/corpus" "$MS" clever,pcre2-jit,pcre2 "$PREFIX" | sed "s/^/$r\t/"
    fi
    node bench/wasm/bench.mjs ${u[@]+"${u[@]}"} "$rows" "$OUT/corpus" "$MS" "$OUT/regex.direct.wasm,$OUT/regex.llvm.wasm" "$PREFIX" | sed "s/^/$r\t/"
  done
  echo "# load after round $r: $(sysctl -n vm.loadavg)"
done
