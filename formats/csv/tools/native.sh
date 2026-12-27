#!/usr/bin/env bash
# The native library of this machine by direct LLVM, with no C on the way:
#   clever c --llvm   ->  LLVM IR, every function free of aborts (`--require-noabort`)
#   opt -O3, llc      ->  one position-independent object
#   llvm-ar, linker   ->  libclever_csv.a and libclever_csv.dylib or .so
# and clever_csv.h and ffi.rs, the declarations of the exports.
#   tools/native.sh DIR
set -euo pipefail
cd "$(dirname "$0")/.."
clever=${CLEVER_BIN:-clever}
d=${1:?usage: tools/native.sh DIR}
for t in opt llc llvm-ar; do
  command -v "$t" > /dev/null || PATH="$PATH:/opt/homebrew/opt/llvm/bin:/usr/local/opt/llvm/bin"
  command -v "$t" > /dev/null || { echo "native.sh: LLVM's $t is not on PATH"; exit 1; }
done
mkdir -p "$d" out
work=$(mktemp -d out/native.XXXXXX)
trap 'rm -rf "$work"' EXIT
abi=$(tools/engine_pkg.sh "$work/engine")/src/abi.clvr
export CLEVER_TV=strict
"$clever" header "$abi" -o "$d/clever_csv.h"
"$clever" rust "$abi" -o "$d/ffi.rs"
"$clever" c "$abi" --llvm --release --require-noabort -o "$work/clever_csv.ll" > /dev/null
opt -O3 "$work/clever_csv.ll" -o "$work/clever_csv.bc"
llc -O3 -relocation-model=pic -filetype=obj "$work/clever_csv.bc" -o "$work/clever_csv.o"
rm -f "$d"/libclever_csv.*
llvm-ar rcs "$d/libclever_csv.a" "$work/clever_csv.o"
exports=$(sed -nE 's/^[a-z].* \*?(clever_csv_[a-z_0-9]+)\(.*/\1/p' "$d/clever_csv.h")
[[ -n $exports ]] || { echo "native.sh: no exports in the header"; exit 1; }
# the C compiler is only the driver of the linker here
if [[ $(uname) == Darwin ]]; then
  sed 's/^/_/' <<< "$exports" > "$work/exports"
  clang -dynamiclib -Wl,-dead_strip -Wl,-exported_symbols_list,"$work/exports" \
    -install_name @rpath/libclever_csv.dylib "$work/clever_csv.o" -o "$d/libclever_csv.dylib"
else
  { echo '{ global:'; sed 's/$/;/' <<< "$exports"; echo 'local: *; };'; } > "$work/exports"
  clang -shared -Wl,--version-script="$work/exports" -Wl,-soname,libclever_csv.so \
    "$work/clever_csv.o" -o "$d/libclever_csv.so"
fi
