#!/usr/bin/env bash
# Checks README.md for Markdown the registry's renderer does not show, then extracts every
# ```clever block of it, builds it against this package and runs it.
# Each block is a whole program that starts with `package NAME` and exits 0 when it got the
# results the text claims. Needs clever 0.4.2.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$HOME/.clever/bin:$HOME/.elan/bin:$PATH"

# Outside code fences: no table rows, no links into the page, no relative links, and no
# bullet continued on an indented line.
awk '
  function bad(what) { print FILENAME ":" FNR ": " what; failed = 1 }
  /^```/ { code = !code; bullet = 0; next }
  code { next }
  {
    text = $0
    gsub(/`[^`]*`/, "code", text)
    if (text ~ /^[ \t]*\|/) bad("table row")
    if (text ~ /\]\(#/) bad("link to an anchor")
    while (match(text, /\]\([^)]*\)/)) {
      target = substr(text, RSTART + 2, RLENGTH - 3)
      if (target !~ /^#/ && target !~ /^(https?:\/\/|mailto:)/) bad("relative link: " target)
      text = substr(text, RSTART + RLENGTH)
    }
    if ($0 ~ /^([-*+]|[0-9]+\.) /) bullet = 1
    else if (bullet && $0 ~ /^[ \t]+[^ \t]/) bad("indented continuation of a bullet")
    else if ($0 !~ /^[ \t]*$/) bullet = 0
  }
  END { exit failed }
' README.md || { echo "FAIL: README.md has Markdown the registry does not render"; exit 1; }

OUT=out/readme
rm -rf "$OUT"
mkdir -p "$OUT"

awk -v out="$OUT" '
  /^```clever[ \t]*$/ && !inside { n++; file = out "/" n ".clvr"; inside = 1; next }
  /^```clever/ && !inside { print "readme.sh: unsupported fence: " $0 > "/dev/stderr"; exit 1 }
  /^```/ && inside { inside = 0; close(file); next }
  inside { print > file }
  END { if (inside) exit 1 }
' README.md

n=0
failed=0
while [[ -f "$OUT/$((n + 1)).clvr" ]]; do
  n=$((n + 1))
  dir="$OUT/$n"
  mkdir "$dir"
  mv "$OUT/$n.clvr" "$dir/main.clvr"
  name=$(sed -n 's/^package \([A-Za-z_][A-Za-z0-9_]*\)$/\1/p' "$dir/main.clvr")
  if [[ -z $name ]]; then
    echo "FAIL: block $n has no package line"
    failed=1
    continue
  fi
  printf '[package]\nname = "%s"\n\n[deps]\ncsv = { path = "../../..", caps = [] }\n\n[[bin]]\nname = "%s"\nentry = "main.clvr"\n' \
    "$name" "$name" > "$dir/clever.toml"
  if (cd "$dir" && clever build --no-lock --release -o build > build.log 2>&1) &&
    "$dir/build/$name" > "$dir/run.log" 2>&1; then
    echo "ok block $n ($name)"
  else
    cat "$dir/build.log"
    [[ -f "$dir/run.log" ]] && cat "$dir/run.log"
    echo "FAIL: block $n ($name)"
    failed=1
  fi
done

if ((n == 0)); then
  echo "FAIL: no clever blocks in README.md"
  exit 1
fi
echo "$n README blocks, built and run"
exit "$failed"
