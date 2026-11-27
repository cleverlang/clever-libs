#!/usr/bin/env bash
# out/wasm/clever_dns.wasm (`clever wasm --direct`, Clever's verified emitter) and
# out/wasm/clever_dns.llvm.wasm (`clever wasm`, the LLVM route), both with
# --require-noabort and strict translation validation; each must pass wasm-validate and
# reach no trap check from an export (tools/wasm_traps.py).
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
mkdir -p out/wasm
tools/clever.sh wasm src/api.clvr --direct --require-noabort -o out/wasm/clever_dns.wasm > /dev/null
tools/clever.sh wasm src/api.clvr --require-noabort -o out/wasm/clever_dns.llvm.wasm > /dev/null
for w in out/wasm/clever_dns.wasm out/wasm/clever_dns.llvm.wasm; do
  wasm-validate --enable-all "$w"
  python3 -I tools/wasm_traps.py "$w" | tail -1 | grep -q '^no trap check reachable from an export$' \
    || { python3 -I tools/wasm_traps.py "$w"; echo "$w: a trap check is reachable"; exit 1; }
  echo "$w: $(wc -c < "$w" | tr -d ' ') bytes, no trap reachable from an export"
done
