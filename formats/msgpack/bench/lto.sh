#!/usr/bin/env bash
# The harness with cross-language LTO, so that clang's and rustc's bitcode are one module and
# `next` can be inlined into the decode loop. Needs Homebrew llvm and lld (their LLVM reads
# rustc's bitcode). Two builds: the inliner's own choice, and `next` marked alwaysinline.
# The C it reads is made by tools/dist.sh (bench/run.sh runs it).
#   bench/lto.sh [workload]
set -euo pipefail
cd "$(dirname "$0")"
L=${LLVM:-/opt/homebrew/opt/llvm/bin}
LD=${LLD:-/opt/homebrew/opt/lld/bin/ld64.lld}
o=$PWD/../out/bench/lto
mkdir -p "$o/bin"
ln -sf "$L/llvm-ar" "$o/bin/ar"   # the system ar cannot index this bitcode
# rustc passes -plugin-opt, which ld64.lld rejects
printf '#!/usr/bin/env bash\na=(); for x; do [[ $x == -Wl,-plugin-opt* ]] || a+=("$x"); done\nexec "%s/clang" "${a[@]}"\n' "$L" > "$o/bin/cc"
chmod +x "$o/bin/cc"
# clang's target-features and tune-cpu attributes make the inliner refuse ("conflicting target
# features") although both sides are built for apple-m1: they are removed
"$L/clang" -std=c11 -O3 -flto -S -emit-llvm ../out/dist/clever_msgpack.c -o - |
    sed -E 's/ "(target-features|tune-cpu)"="[^"]*"//g' > "$o/plain.ll"
sed -E '/^define .*@clever_msgpack_next\(/ s/ (#[0-9]+)/ alwaysinline \1/' "$o/plain.ll" > "$o/forced.ll"
for v in plain forced; do
    "$L/llvm-as" "$o/$v.ll" -o "$o/$v.o"
    PATH="$o/bin:$PATH" MSGPACK_OBJ="$o/$v.o" CARGO_TARGET_DIR="$o/$v" CARGO_PROFILE_RELEASE_LTO=fat \
        RUSTFLAGS="-Clinker-plugin-lto -Clinker=$o/bin/cc -Clink-arg=-fuse-ld=$LD" cargo build -q --release
    bin=$o/$v/release/msgpack-bench
    # calls of `next` left in the binary (the decode loop is one of its users)
    echo "LTO, $v: $("$L/llvm-objdump" -d --no-show-raw-insn "$bin" | grep -cE 'bl[[:space:]].*<_clever_msgpack_next>' || true) calls of next"
    "$bin" "$@"
done
