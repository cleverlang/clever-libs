#!/usr/bin/env bash
# The engine alone (tools/engine_pkg.sh) must be free of aborts: every export and every function
# marked `@noabort(strict)` proven so, no trap site left, no trap call in the C.
set -euo pipefail
cd "$(dirname "$0")/.."
clever=${CLEVER_BIN:-clever}
export CLEVER_TV=strict
pkg=$(tools/engine_pkg.sh out/engine-noabort)
for f in abi abi_parallel; do
  "$clever" c "$pkg/src/$f.clvr" --require-noabort -o "$pkg/$f.c" > "$pkg/$f.log" 2>&1 || { cat "$pkg/$f.log"; exit 1; }
  if grep -q FAILED "$pkg/$f.log"; then grep FAILED "$pkg/$f.log"; exit 1; fi
  "$clever" checks "$pkg/src/$f.clvr" > "$pkg/$f.sites"
  tail -1 "$pkg/$f.sites" | grep -q '^total: 0 sites' || { cat "$pkg/$f.sites"; exit 1; }
  echo "$f: $(tail -1 "$pkg/$f.sites")"
done
marked=$(grep -c '@noabort(strict)' $(find "$pkg/src" -name '*.clvr') | awk -F: '{ n += $2 } END { print n }')
bare=$(grep -B1 -h '^export fun' "$pkg"/src/*.clvr | grep -vc -e '^export' -e '^@noabort(strict)' -e '^--' || true)
[[ $bare == 0 ]] || { echo "an export is not @noabort(strict)"; exit 1; }
calls=$(grep -v '^ \*' "$pkg/abi.c" | grep -c '__builtin_trap()' || true)
[[ $calls == 0 ]] || { echo "$calls trap calls in the C"; exit 1; }
echo "$marked functions @noabort(strict), $(grep -h '^export fun' "$pkg"/src/*.clvr | wc -l | tr -d ' ') of them exports; no trap site, no trap call"
