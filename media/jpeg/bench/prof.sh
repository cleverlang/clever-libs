#!/usr/bin/env bash
# Self-time profile of Clever's code on one image: bench/prof.sh dec|enc FILE [JPEG.c]
# (macOS `sample`, 3 s; the build keeps line-free symbols, every C function its own).
set -euo pipefail
cd "$(dirname "$0")/.."
m=$1; f=$2; c=${3:-out/b/now.c}; o=out/b; tag=$(basename "$f" .jpg)-$m-$$
clang -O3 -mcpu=native -w -I $o -DPROF_LOOP bench/c/profloop.c "$c" -o $o/prof-$tag
$o/prof-$tag "$m" "$f" 5 & p=$!
sleep 0.4; sample $p 3 1 -mayDie -file $o/prof-$tag.txt > /dev/null 2>&1 || true
wait $p || true
echo "== $m $(basename "$f")"
sed -n '/Sort by top of stack/,/^Binary/p' $o/prof-$tag.txt | grep -v '^$' | sed -n 2,14p
rm -f $o/prof-$tag
