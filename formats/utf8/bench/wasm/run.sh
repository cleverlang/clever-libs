#!/usr/bin/env bash
# BENCHMARKS.md's WebAssembly tables: out/dist/clever_utf8.wasm (clever wasm --direct) and the
# LLVM route (tools/build_wasm.sh) against the Rust crates built for wasm32 with +simd128
# (bench/wasm/rust), under node --no-maglev. Run it under the host lock.
#   bench/wasm/run.sh [ROUNDS] [MS] [OUT.json] [FILTER]
set -euo pipefail
cd "$(dirname "$0")/../.."
rounds=${1:-15}; ms=${2:-20}; out=${3:-out/bench/wasm.json}; filter=${4:-.}
mkdir -p out/bench
python3 -I bench/corpus.py out/corpus > /dev/null
tools/dist.sh out/dist > /dev/null
tools/build_wasm.sh > /dev/null
(cd bench/wasm/rust && RUSTFLAGS="-C target-feature=+simd128" cargo build --offline --release -q --target wasm32-unknown-unknown)
files=$(ls out/corpus/*.utf8 out/corpus/*.b64raw | grep -E "$filter")
node --no-maglev bench/wasm/bench.mjs out/dist/clever_utf8.wasm out/wasm/clever_utf8.llvm.wasm \
  bench/wasm/rust/target/wasm32-unknown-unknown/release/utf8wasm.wasm "$rounds" "$ms" $files > "$out"
echo "bench: $(grep -c '"op"' "$out") workloads -> $out"
