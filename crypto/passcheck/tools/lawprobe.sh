#!/usr/bin/env bash
# Proves each law alone (a scratch copy of src/ with every other law removed), with a timeout,
# to find the slow or failing ones while editing:  tools/lawprobe.sh [SECONDS] [FILE...]
set -uo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
t=${1:-60}; shift || true
files=("$@"); [[ ${#files[@]} == 0 ]] && files=("$here"/src/*.clvr)
tmp=$(mktemp -d)
for f in "${files[@]}"; do
  f=$(cd "$(dirname "$f")" && pwd)/$(basename "$f")
  for law in $(grep -oE '^law [a-z_0-9]+' "$f" | awk '{print $2}'); do
    rm -rf "$tmp/src" && cp -R "$here/src" "$here/clever.toml" "$tmp/"
    python3 - "$tmp/src" "$(basename "$f")" "$law" <<'PY'
import os, re, sys
d, target, keep = sys.argv[1:]
for fn in os.listdir(d):
    if not fn.endswith(".clvr"): continue
    p = os.path.join(d, fn); s = open(p).read()
    out, skip = [], False
    for ln in s.split("\n"):
        m = re.match(r"law ([a-z_0-9]+)", ln)
        if m: skip = not (fn == target and m.group(1) == keep)
        elif skip and not (ln.startswith(" ") or ln == ""): skip = False
        if not skip: out.append(ln)
    open(p, "w").write("\n".join(out))
PY
    start=$(date +%s)
    res=$(cd "$tmp/src" && PATH="$HOME/.elan/bin:$PATH" timeout "$t" "$here/tools/clever.sh" prove "$(basename "$f")" -o /dev/null 2>&1 | grep -E "^(proven|FAILED|failed|unproven)" | head -1)
    echo "$(basename "$f") $law $(( $(date +%s) - start ))s ${res:-TIMEOUT}"
  done
done
rm -rf "$tmp"
