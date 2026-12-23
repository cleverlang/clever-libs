#!/bin/bash
# so.sh NAME : compile current sources to NAME.c / NAME.so
export PATH="/Users/betterclever/projects/clever/worktrees/speed043/clever-0.4.2/bin:/opt/homebrew/opt/llvm@23/bin:/Users/betterclever/.elan/bin:$PATH"
cd "$(dirname "$0")"; H=/Users/betterclever/projects/clever/worktrees/c2-blitz/lib-lz4/codecs/lz4
(cd $H && CLEVER_TV=strict clever c src/api.clvr --require-noabort -o "$OLDPWD/$1.c") > $1.log 2>&1 || { cat $1.log; exit 1; }
clang -O3 -mcpu=native -w -shared -fPIC $1.c -o $1.so
