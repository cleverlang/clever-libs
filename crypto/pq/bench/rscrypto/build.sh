#!/usr/bin/env bash
# Builds out/rscrypto-combo/target/release/librust_pq.a: the bench/rust oracles (RustCrypto, libcrux)
# plus rscrypto 0.14.0 (bench/rscrypto/rsc.rs) in ONE staticlib, so the two Rust runtimes don't clash.
# Run under the host lock:  tools/heavy.sh bench/rscrypto/build.sh
set -euo pipefail
cd "$(dirname "$0")/../.."
crate=out/rscrypto-combo
rm -rf "$crate/src"
mkdir -p "$crate/src"
cp bench/rust/src/*.rs "$crate/src/"
cp bench/rscrypto/rsc.rs "$crate/src/rsc.rs"
printf '\nmod rsc;\n' >> "$crate/src/lib.rs"
cp bench/rscrypto/Cargo.toml.combined "$crate/Cargo.toml"
cp bench/rscrypto/Cargo.lock "$crate/Cargo.lock"
RUSTFLAGS="-C target-cpu=native" cargo build --manifest-path "$crate/Cargo.toml" --release --locked
echo "built $crate/target/release/librust_pq.a"
