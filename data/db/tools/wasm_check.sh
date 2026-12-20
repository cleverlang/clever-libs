#!/usr/bin/env bash
# The core wasm module has no import and no `unreachable` (so no trap instruction but the
# engine's own memory bounds).   tools/wasm_check.sh MODULE.wasm
set -euo pipefail
wat=$(mktemp)
trap 'rm -f "$wat"' EXIT
wasm2wat --enable-all "$1" > "$wat"
u=$(grep -cw unreachable "$wat" || true)
i=$(grep -c '(import' "$wat" || true)
c=$(grep -c call_indirect "$wat" || true)
echo "wasm: $u unreachable, $i imports, $c indirect calls"
[[ $u == 0 && $i == 0 && $c == 0 ]]
