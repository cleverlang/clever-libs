#!/usr/bin/env bash
# Builds and runs the examples of README.md: every ```clever block is a whole program that starts
# with `package NAME` and exits 0 when it got the results the text claims, every ```c block one
# that is linked with the library of tools/native.sh.
set -euo pipefail
cd "$(dirname "$0")/.."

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

awk -v out="$OUT" '
  /^```c$/ && !inside { n++; file = out "/" n ".c"; inside = 1; next }
  /^```/ && inside { inside = 0; close(file); next }
  inside { print > file }
' README.md
tools/native.sh "$OUT/dist"
for f in "$OUT"/*.c; do
  if clang -std=c11 -Wall -Werror -Iinclude "$f" -L"$OUT/dist" -lclever_csv \
    -Wl,-rpath,"$PWD/$OUT/dist" -o "$f.out" && "$f.out"; then
    echo "ok $f"
  else
    echo "FAIL: $f"
    failed=1
  fi
done

if ((n == 0)); then
  echo "FAIL: no clever blocks in README.md"
  exit 1
fi
echo "$n README blocks, built and run"
exit "$failed"
