#!/usr/bin/env bash
# Builds bench/rust/target/release/librust_pq.a with -C target-cpu=native.
# Run under the host lock:
#   /Users/betterclever/projects/cleverlang/tools/heavy.sh bench/rust/build.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
export RUSTFLAGS="-C target-cpu=native"
locked=()
[[ -f "$here/Cargo.lock" ]] && locked=(--locked)
cargo build --manifest-path "$here/Cargo.toml" --release ${locked[@]+"${locked[@]}"}
echo "built $here/target/release/librust_pq.a"
