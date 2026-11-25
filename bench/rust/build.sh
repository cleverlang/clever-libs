#!/usr/bin/env bash
# Builds bench/rust (quiche 0.30.1 and its BoringSSL, --release, fat LTO, -C target-cpu=native)
# into OUTDIR/libquicrust.a. Cargo's home and target directories are in out/, never in $HOME.
#   bench/rust/build.sh OUTDIR
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$1"; dst=$(cd "$1" && pwd)
export CARGO_HOME="$root/out/cargo-home" CARGO_TARGET_DIR="$root/out/cargo-target" RUSTFLAGS="-C target-cpu=native"
cargo build --manifest-path "$root/bench/rust/Cargo.toml" --release $([[ -f $root/bench/rust/Cargo.lock ]] && echo --locked)
cp "$CARGO_TARGET_DIR/release/libquicrust.a" "$dst/libquicrust.a"
