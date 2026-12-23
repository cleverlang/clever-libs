#!/usr/bin/env bash
# One C file for every host: the package as src/ has it (AArch64, x86-64 without AVX2 and
# portable), and with targets/x86 where the compiler is told that the host has AVX2
# (-mavx2, -march=x86-64-v3, ...). Both parts are `clever c --require-noabort` output.
#   tools/build_c.sh OUT.c
set -euo pipefail
cd "$(dirname "$0")/.."
export CLEVER_TV=strict
out=$1
t=$(mktemp -d)
trap 'rm -r "$t"' EXIT
tools/clever.sh c src/api.clvr --require-noabort -o "$t/base.c" > /dev/null
tools/clever.sh c "$(tools/target_src.sh x86)" --require-noabort -o "$t/x86.c" > /dev/null
{
  echo '/* Two builds of one package (tools/build_c.sh); the compiler options pick one. */'
  echo '#if defined(__x86_64__) && defined(__AVX2__) && !defined(CLEVER_NO_HW)'
  cat "$t/x86.c"
  echo '#else'
  cat "$t/base.c"
  echo '#endif'
} > "$out"
