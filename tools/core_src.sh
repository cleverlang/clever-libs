#!/usr/bin/env bash
# The core modules as a package of their own in DIR: without the device layer, whose use of
# `Fs` brings the prelude's capability models into the program.   tools/core_src.sh DIR
set -euo pipefail
cd "$(dirname "$0")/.."
rm -rf "$1" && mkdir -p "$1"
for f in bytes crc32c page pager btree wal mvcc api laws; do cp "src/$f.clvr" "$1/"; done
cp src/clever.toml "$1/"
