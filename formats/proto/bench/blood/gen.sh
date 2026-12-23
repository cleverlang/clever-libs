#!/usr/bin/env bash
# DIR/clever_proto.c and headers for bench/blood/logs.proto: this package's sources with that
# message in place of src/schemas.clvr.
#   bench/blood/gen.sh DIR
set -euo pipefail
cd "$(dirname "$0")/../.."
d=$1; mkdir -p "$d/src"
export CLEVER_TV=${CLEVER_TV:-strict}
for f in varint batch wire utf8 errors; do cp "src/$f.clvr" "$d/src/"; done
cp src/clever.toml "$d/src/"
python3 -I tools/protoc_clever.py bench/blood/logs.proto --roots LogBatch --clv "$d/src/schemas.clvr" --entry "$d/src/api.clvr" --entry-base src/api.in --header "$d/clever_proto_schemas.h"
tools/clever.sh c "$d/src/api.clvr" --require-noabort -o "$d/clever_proto.c" > "$d/log" 2>&1 || { grep -v ": proven" "$d/log" | cut -c1-600; exit 1; }
tools/clever.sh header "$d/src/api.clvr" -o "$d/clever_proto.h"
