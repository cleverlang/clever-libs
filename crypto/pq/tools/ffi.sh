#!/usr/bin/env bash
# The native library of this host, straight from LLVM IR (no C): runs the repository's
# tools/ffi/ship.py on this package into out/ffi/pq/ (git ignores it), where the Makefile, CMake,
# Zig, SwiftPM and bindings/ look for lib/<target>/libclv_pq.a and wasm/pq.wasm.
#   tools/ffi.sh            build
#   tools/ffi.sh --target   print this host's target name only
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
case "$(uname -s)-$(uname -m)" in
  Darwin-arm64) target=darwin-arm64 ;;
  Linux-x86_64) target=linux-x86_64 ;;
  Linux-aarch64 | Linux-arm64) target=linux-arm64 ;;
  *) echo "tools/ffi.sh: no Direct LLVM target for $(uname -s)-$(uname -m)" >&2; exit 2 ;;
esac
if [[ ${1:-} == --target ]]; then echo "$target"; exit; fi
exec python3 "$here/../../tools/ffi/ship.py" crypto/pq --targets "$target" --out "$here/out/ffi"
