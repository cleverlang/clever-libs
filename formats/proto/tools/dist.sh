#!/usr/bin/env bash
# out/dist/ (or DIR): the generated C and Wasm, a local build that git ignores, and the header,
# checked in as include/. From src/ by the pinned compiler (tools/clever.sh):
#   clever_proto.c      `clever c --require-noabort` (one translation unit, no dependencies)
#   clever_proto.h      `clever header` (the exports' prototypes)
#   clever_proto.wasm   `clever wasm --require-noabort` (the LLVM route: no imports, no
#                       `unreachable`)
# Strict translation validation throughout. tests/run.sh checks that include/ is current.
#   tools/dist.sh [DIR]
set -euo pipefail
cd "$(dirname "$0")/.."
d=${1:-out/dist}
mkdir -p "$d"
export CLEVER_TV=strict
tools/clever.sh c src/api.clvr --require-noabort -o "$d/clever_proto.c" > /dev/null
# the generated banner explains the general trap model; this file has no trap site, and the
# words are taken out of the comment so a plain grep says so too
perl -0pi -e 's/\n \*   Traps \(overflow.*?__builtin_trap\(\): the process dies with SIGILL \/ SIGTRAP\.\n/\n *   No function of this file can trap: every one was built with --require-noabort.\n/s; s/ If a call traps, the memory behind its &mut pointers is unspecified\.//' "$d/clever_proto.c"
tools/clever.sh header src/api.clvr -o "$d/clever_proto.h"
perl -0pi -e 's/ \*   a trap ends the process \(__builtin_trap\); `&mut` memory is then unspecified\n//g' "$d/clever_proto.h"
tools/clever.sh wasm src/api.clvr --require-noabort -o "$d/clever_proto.wasm" > /dev/null
wasm-validate --enable-all "$d/clever_proto.wasm"
n=$(wasm-objdump -d "$d/clever_proto.wasm" | grep -cw unreachable || true)
i=$(wasm-objdump -x "$d/clever_proto.wasm" | grep -c '^Import' || true)
t=$(grep -cE '__builtin_trap|clv_trap|\babort\b' "$d/clever_proto.c" || true)
[[ $n == 0 && $i == 0 && $t == 0 ]] || { echo "dist: $t traps in C, $n unreachable and $i import sections in wasm" >&2; exit 1; }
# without DIR this is a refresh: the checked-in header follows the sources
[[ $# -gt 0 ]] || { mkdir -p include && cp "$d/clever_proto.h" include/; }
echo "dist: $(wc -c < "$d/clever_proto.c" | tr -d ' ') bytes of C, $(wc -c < "$d/clever_proto.wasm" | tr -d ' ') bytes of wasm; 0 traps, 0 unreachable, 0 imports"
