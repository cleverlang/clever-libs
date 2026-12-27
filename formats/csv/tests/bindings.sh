#!/usr/bin/env bash
# The bindings of bindings/ over the libraries that tools/dist.sh put in DIR. Python, Rust and
# JavaScript always; Go, Java (JDK 22 or later) and Swift where they are installed.
#   tests/bindings.sh [DIR]
set -euo pipefail
cd "$(dirname "$0")/.."
root=$PWD
dist=$(cd "${1:-out/dist}" && pwd)
o=$root/out/bindings; rm -rf "$o"; mkdir -p "$o/static"
# alone, or the linker takes the shared library beside it
cp "$dist/libclever_csv.a" "$o/static/"
shared=$dist/libclever_csv.so; [[ -f $shared ]] || shared=$dist/libclever_csv.dylib
ran=(); skipped=()

python() {
  CLEVER_CSV_LIB=$shared PYTHONPATH=bindings/python PYTHONDONTWRITEBYTECODE=1 \
    python3 bindings/python/tests/test_clever_csv.py
  CLEVER_CSV_LIB=$shared PYTHONPATH=bindings/python PYTHONDONTWRITEBYTECODE=1 \
    python3 -m doctest bindings/python/clever_csv/__init__.py
}
rust() {
  CLEVER_CSV_LIB_DIR=$dist CARGO_TARGET_DIR=$root/out/rust \
    cargo test --quiet --manifest-path bindings/rust/Cargo.toml
}
js() {  # as npm would have it, with each of the two modules
  local m
  for m in clever_csv.wasm clever_csv.simd.wasm; do
    mkdir -p "$o/js/$m/dist"
    cp bindings/js/* "$o/js/$m/"
    cp "$dist/$m" "$o/js/$m/dist/csv.wasm"
    node "$o/js/$m/test.mjs"
  done
}
go_() { (cd bindings/go && go vet . && CGO_LDFLAGS="-L$o/static" go test -count=1 .); }
java_() {
  "$1/javac" -Xlint:all,-restricted -Werror -encoding UTF-8 -d "$o/java" $(find bindings/java -name '*.java')
  "$1/java" --enable-native-access=ALL-UNNAMED -Dclever.csv.library="$shared" -cp "$o/java" \
    dev.cleverlang.csv.CleverCsvCheck
}
swift_() {
  local s=bindings/swift/Sources
  swiftc -parse-as-library -emit-library -static -emit-module -module-name CleverCsv -I "$s/CCleverCsv" \
    "$s/CleverCsv/CleverCsv.swift" -emit-module-path "$o/CleverCsv.swiftmodule" -o "$o/static/libCleverCsv.a"
  swiftc -I "$o" -I "$s/CCleverCsv" bindings/swift/Tests/main.swift -L "$o/static" -lCleverCsv \
    -lclever_csv -o "$o/swift-check"
  "$o/swift-check"
}

python; ran+=(python)
rust; ran+=(rust)
js; ran+=(js)
if command -v go > /dev/null; then go_; ran+=(go); else skipped+=(go); fi
jdk=
for d in "${JAVA_HOME:-/nonexistent}/bin" "$(dirname "$(command -v javac || echo /nonexistent/x)")" \
  /opt/homebrew/opt/openjdk/bin; do
  v=$("$d/javac" -version 2>/dev/null | sed -nE 's/^javac ([0-9]+).*/\1/p' || true)
  if [[ -n $v && $v -ge 22 ]]; then jdk=$d; break; fi
done
if [[ -n $jdk ]]; then java_ "$jdk"; ran+=(java); else skipped+=(java); fi
if command -v swiftc > /dev/null; then swift_; ran+=(swift); else skipped+=(swift); fi
echo "bindings tested: ${ran[*]}${skipped[*]:+; NOT tested, not installed: ${skipped[*]}}"
