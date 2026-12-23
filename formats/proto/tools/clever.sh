#!/usr/bin/env bash
# Runs the pinned Clever compiler, deps/clever/clever (tools/pin_compiler.sh copies it from
# the cleverlang checkout), or $CLEVER_BIN if set.
#
# The pinned compiler is older than the `.clvr` file name: it wants `.clv`. For it, the
# directory of every `.clvr` argument is mirrored to out/clv/, with the old names, and the
# argument points there. (Later compilers take the files as they are, but put a stack check in
# every recursive function, so the messages that recurse are not @noabort(strict) with them.)
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
export PATH="$HOME/.elan/bin:$PATH"
bin=${CLEVER_BIN:-$here/deps/clever/clever}
[[ -x $bin ]] || { echo "tools/clever.sh: no compiler at $bin (run tools/pin_compiler.sh)" >&2; exit 2; }
[[ -n ${CLEVER_BIN:-} ]] && exec "$bin" "$@"
args=()
for x in "$@"; do
  if [[ $x == *.clvr && -f $x ]]; then
    d=$(cd "$(dirname "$x")" && pwd)
    m=$here/out/clv/$(printf %s "$d" | shasum | cut -c1-12)
    mkdir -p "$m"
    [[ -f $d/clever.toml ]] && { cmp -s "$d/clever.toml" "$m/clever.toml" || cp "$d/clever.toml" "$m/"; }
    for f in "$m"/*.clv; do [[ ! -e $f || -f $d/$(basename "$f")r ]] || rm -f "$f"; done
    for f in "$d"/*.clvr; do
      t=$m/$(basename "${f%r}")
      cmp -s "$f" "$t" || { cp "$f" "$t.$$" && mv "$t.$$" "$t"; }
    done
    x=$m/$(basename "${x%r}")
  fi
  args+=("$x")
done
exec "$bin" "${args[@]}"
