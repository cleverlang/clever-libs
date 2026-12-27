#!/usr/bin/env bash
# out/dist/ (or DIR): the generated C and Wasm, a local build that git ignores, and the header,
# checked in as include/. From src/:
#   clever_msgpack.c      `clever c --require-noabort` (one translation unit, no dependencies)
#   clever_msgpack.h      `clever header` (the exports' prototypes), its output unchanged
#   clever_msgpack.wasm   `clever wasm --require-noabort --direct` (no imports)
# Strict translation validation throughout; the output is the same on every run. tests/run.sh
# checks that include/ is current.
#
# `clever header` (0.4.2) declares int64_t, int8_t and uint64_t * where the C defines
# uint64_t, uint8_t and uint8_t *: compile the C on its own and include the header only in
# the calling code; a single translation unit cannot hold both. They do not agree at the ABI
# for I8 (on arm64 the C assumes a zero-extended argument, a caller of the header may
# sign-extend). This library uses only the low byte of an extension type, and tests/ffi calls
# all 256 through the header.
#   tools/dist.sh [DIR]
set -euo pipefail
cd "$(dirname "$0")/.."
d=${1:-out/dist}
mkdir -p "$d"
export CLEVER_TV=strict
clever c src/api.clvr --require-noabort -o "$d/clever_msgpack.c" > /dev/null
# the generated banner explains the general trap model; this file has no trap site, and the
# words are taken out of the comment so a plain grep says so too
perl -0pi -e 's/\n \*   Traps \(overflow.*?__builtin_trap\(\): the process dies with SIGILL \/ SIGTRAP\.\n/\n *   No function of this file can trap: every one was built with --require-noabort.\n/s; s/ If a call traps, the memory behind its &mut pointers is unspecified\.//' "$d/clever_msgpack.c"
clever header src/api.clvr -o "$d/clever_msgpack.h" > /dev/null
clever wasm src/api.clvr --require-noabort --direct -o "$d/clever_msgpack.wasm" > /dev/null
t=$(grep -cE '__builtin_trap|clv_trap|\babort\b' "$d/clever_msgpack.c" || true)
i=$(node -e 'console.log(WebAssembly.Module.imports(new WebAssembly.Module(require("fs").readFileSync(process.argv[1]))).length)' "$d/clever_msgpack.wasm")
[[ $t == 0 && $i == 0 ]] || { echo "dist: $t traps in C, $i imports in wasm" >&2; exit 1; }
# without DIR this is a refresh: the checked-in header follows the sources
[[ $# -gt 0 ]] || { mkdir -p include && cp "$d/clever_msgpack.h" include/; }
echo "dist: $(wc -c < "$d/clever_msgpack.c" | tr -d ' ') bytes of C, $(wc -c < "$d/clever_msgpack.wasm" | tr -d ' ') bytes of wasm; no trap call, no import"
