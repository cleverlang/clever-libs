#!/usr/bin/env bash
# out/dist/ (or DIR, a local build that git ignores; the header is checked in as include/): regenerated from src/ under CLEVER_TV=strict; tests/run.sh checks that include/ is current.
#   clever_db_core.c     `clever c --require-noabort` of the core modules (no dependencies)
#   clever_db_core.h     `clever header` + src/abi.h
#   clever_db_core.wasm  `clever wasm --require-noabort` (no imports, no `unreachable`)
#   clever_db.c, .h      the database on files: `clever c --caps=host` of src/host.clvr
#                        (link with Clever's runtime/clever_io.c)
#   tools/dist.sh [DIR]
set -euo pipefail
cd "$(dirname "$0")/.."
d=${1:-out/dist}
mkdir -p "$d"
export CLEVER_TV=strict
core=out/core
tools/core_src.sh "$core"
tools/clever.sh c "$core/api.clvr" --require-noabort -o "$d/clever_db_core.c" > /dev/null
tools/clever.sh header "$core/api.clvr" -o "$d/h.tmp"
cat "$d/h.tmp" src/abi.h > "$d/clever_db_core.h"
CLEVER_WASM_CFLAGS="-O3 -Wl,-z,stack-size=262144" \
  tools/clever.sh wasm "$core/api.clvr" --require-noabort -o "$d/clever_db_core.wasm" > /dev/null
tools/clever.sh c src/host.clvr --caps=host -o "$d/clever_db.c" > /dev/null
tools/clever.sh header src/host.clvr --caps=host -o "$d/h.tmp"
cat "$d/h.tmp" src/abi.h > "$d/clever_db.h"
rm -f "$d/h.tmp"
# without DIR this is a refresh: the checked-in header follows the sources
[[ $# -gt 0 ]] || { mkdir -p include && cp "$d/clever_db.h" "$d/clever_db_core.h" include/; }
echo "dist: $(wc -c < "$d/clever_db_core.c" | tr -d ' ') B core C, $(wc -c < "$d/clever_db_core.wasm" | tr -d ' ') B wasm, $(wc -c < "$d/clever_db.c" | tr -d ' ') B file database C"
