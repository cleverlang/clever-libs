#!/usr/bin/env bash
# Trap sites in a generated C file: __builtin_trap, clv_trap or abort( in the code. Comments
# do not count (the ABI comment at the top of every generated file mentions __builtin_trap).
#   tools/c_traps.sh FILE.c
set -euo pipefail
n=$(python3 -I - "$1" <<'PY'
import re, sys
s = re.sub(r"/\*.*?\*/", "", open(sys.argv[1]).read(), flags=re.S)
s = re.sub(r"//[^\n]*", "", s)
print(len(re.findall(r"__builtin_trap|clv_trap|__builtin_unreachable|(?<![A-Za-z0-9_])abort\s*\(", s)))
PY
)
echo "C: $n trap sites"
[[ $n == 0 ]]
