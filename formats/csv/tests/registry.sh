#!/usr/bin/env bash
# Checks the sources with the compiler the registry uses on uploads, cleverc, at the commit
# pinned below. `clever-pkg publish --dry-run` does not do this.
#
#   tests/registry.sh [--offline]
#
# Without --offline it first asks the registry which cleverc commit it runs and fails when
# that is no longer the pinned one. CLEVERC_CORE=path reuses a built cleverc-core; the caller
# then answers for it being the pinned commit. CLEVER_LIB=path names the toolchain's `lib`.
# Needs clever 0.4.2, git and a C compiler. The build takes about a minute.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$HOME/.clever/bin:$HOME/.elan/bin:$PATH"

PIN=13b0f86e4b7312e507d2e5ac1179237833749b17
REPO=https://github.com/cleverlang/cleverc.git
HEALTH=https://pkg.cleverlang.org/v1/health

die() { echo "FAIL: $*" >&2; exit 1; }

case ${1:-} in
  "")
    health=$(curl -fsS --proto '=https' --max-time 30 "$HEALTH") ||
      die "cannot read $HEALTH (use --offline to skip this)"
    live=$(printf '%s' "$health" | sed -nE 's/.*"cleverc_commit"[[:space:]]*:[[:space:]]*"([0-9a-f]{7,40})".*/\1/p')
    [[ -n $live ]] || die "no cleverc_commit in the answer of $HEALTH"
    [[ $PIN == "$live"* ]] ||
      die "the registry now compiles with cleverc $live, this script pins ${PIN:0:7}: update PIN and run again"
    echo "ok the registry reports cleverc $live"
    ;;
  --offline) ;;
  *) die "usage: registry.sh [--offline]" ;;
esac

lib=
for d in "${CLEVER_LIB:-}" "$HOME/.clever/toolchains/current/lib" "$HOME/.clever/lib"; do
  if [[ -n $d && -d $d/std && -d $d/prelude ]]; then lib=$d; break; fi
done
[[ -n $lib ]] || die "no toolchain lib with std/ and prelude/ found; set CLEVER_LIB"

core=${CLEVERC_CORE:-}
which="cleverc ${PIN:0:7}"
if [[ -n $core ]]; then which="CLEVERC_CORE=$core"; fi
if [[ -z $core ]]; then
  dir=out/cleverc
  if [[ ! -d $dir/.git ]]; then
    git init -q "$dir"
  fi
  if [[ $(git -C "$dir" rev-parse -q --verify HEAD || true) != "$PIN" ]]; then
    git -C "$dir" fetch -q --depth 1 "$REPO" "$PIN"
    git -C "$dir" checkout -q --detach "$PIN"
    rm -rf "$dir/out"
  fi
  core=$dir/out/stage1/cleverc-core
  if [[ ! -x $core ]]; then
    echo "building cleverc ${PIN:0:7}"
    mkdir -p "$dir/out/stage1"
    (cd "$dir" && clever c src/main.clvr --exe -o out/stage1/cleverc-core) || die "cleverc did not build"
  fi
fi
[[ -x $core ]] || die "$core is not an executable"
core=$(cd "$(dirname "$core")" && pwd)/$(basename "$core")

# cleverc-core resolves paths from /, so run it there with the leading slash removed.
lib=$(cd "$lib" && pwd -P)
srcs=()
for f in "$PWD"/src/*.clvr; do srcs+=("${f#/}"); done
if out=$(cd / && "$core" check "${srcs[@]}" --std "${lib#/}/std" --prelude "${lib#/}/prelude" 2>&1) &&
  [[ $out == ok:* ]]; then
  echo "$out"
  echo "ok $which accepts src/"
else
  echo "$out"
  die "$which rejects src/"
fi
