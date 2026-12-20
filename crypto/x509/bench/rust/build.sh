#!/usr/bin/env bash
# Builds rustls-webpki's side (OUTDIR/libwebpki_shim.a), offline from the local cargo
# cache; release profile (Cargo.toml), -C target-cpu=native. Heavy: run under the lock,
#   tools/heavy.sh bench/rust/build.sh OUTDIR
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
[[ $# -eq 1 ]] || { echo "usage: $0 OUTDIR" >&2; exit 2; }
mkdir -p "$1"; out=$(cd "$1" && pwd)
export RUSTFLAGS="-C target-cpu=native"
locked=(); [[ -f $here/Cargo.lock ]] && locked=(--locked)
cargo build --manifest-path "$here/Cargo.toml" --offline --release ${locked[@]+"${locked[@]}"} --lib
cp "$here/target/release/libwebpki_shim.a" "$out/libwebpki_shim.a"
echo "built $out/libwebpki_shim.a"
