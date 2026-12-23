#!/bin/bash
# lin.sh NAME.. : ship NAME.c, build v3 .so
cd "$(dirname "$0")"; for n in "$@"; do F+=($n.c); done
rsync -a "${F[@]}" clevergcp:bvc/c2/lib-lz4/
ssh clevergcp "cd ~/bvc/c2/lib-lz4; for n in $*; do clang -O3 -march=x86-64-v3 -w -shared -fPIC \$n.c -o \$n.so & done; wait"
