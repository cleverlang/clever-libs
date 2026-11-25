#!/usr/bin/env bash
# Builds bench/rust against russh 0.65.4 (crates.io, its SHA-256 pinned here) with bench_shim.rs
# added to a copy of its sources: --release, -C target-cpu=native, fat LTO. The library and the
# interop peer go to OUTDIR. Cargo's home and target directories are in out/, never in $HOME.
#   bench/rust/build.sh OUTDIR
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$1"; dst=$(cd "$1" && pwd)
sum=$(cat "$root/bench/rust/russh.sha256")
d="$root/out/russh"
mkdir -p "$d"
if [[ ! -f $d/russh.crate ]]; then curl -sSfL -o "$d/russh.crate" https://static.crates.io/crates/russh/russh-0.65.4.crate; fi
[[ $(shasum -a 256 "$d/russh.crate" | cut -d' ' -f1) == "$sum" ]] || { echo "russh.crate: wrong checksum" >&2; exit 1; }
rm -rf "${d:?}/russh-0.65.4"
tar xzf "$d/russh.crate" -C "$d"
cp "$root/bench/rust/bench_shim.rs" "$d/russh-0.65.4/src/bench_shim.rs"
printf '\n#[doc(hidden)]\npub mod bench_shim;\n' >> "$d/russh-0.65.4/src/lib_inner.rs"
export CARGO_HOME="$root/out/cargo-home" CARGO_TARGET_DIR="$root/out/cargo-target" RUSTFLAGS="-C target-cpu=native"
lock=--locked; [[ -f $root/bench/rust/Cargo.lock ]] || lock=
cargo build --manifest-path "$root/bench/rust/Cargo.toml" --release $lock
cp "$CARGO_TARGET_DIR/release/libsshrust.a" "$CARGO_TARGET_DIR/release/russh_peer" "$dst/"
