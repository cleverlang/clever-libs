#!/usr/bin/env bash
# Builds bench/rust (BoringTun 0.7.1, --release, -C target-cpu=native, fat LTO) into
# OUTDIR/libwgrust.a. Cargo's home and target directories are in out/, never in $HOME.
#   bench/rust/build.sh OUTDIR
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$1"; dst=$(cd "$1" && pwd)
export CARGO_HOME="$root/out/cargo-home" CARGO_TARGET_DIR="$root/out/cargo-target" RUSTFLAGS="-C target-cpu=native"
cargo build --manifest-path "$root/bench/rust/Cargo.toml" --release --locked
cp "$CARGO_TARGET_DIR/release/libwgrust.a" "$dst/libwgrust.a"
