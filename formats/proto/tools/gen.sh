#!/usr/bin/env bash
# Regenerates what tools/protoc_clever.py makes of proto/*.proto: src/schemas.clvr, src/api.clvr
# (src/api.in and the messages' exports), include/clever_proto_schemas.h, out/schema.json.
#   tools/gen.sh [--check]    --check: fail if a committed file differs
set -euo pipefail
cd "$(dirname "$0")/.."
roots=TestAll,LogBatch,Envelope,AddressBook,AddressBookLite,Nothing
d=.
[[ ${1:-} == --check ]] && d=out/gencheck
mkdir -p $d/src $d/include out
python3 -I tools/protoc_clever.py proto/addressbook.proto proto/conformance.proto proto/orderbook.proto proto/telemetry.proto \
  --roots $roots --clv $d/src/schemas.clvr --entry $d/src/api.clvr --entry-base src/api.in \
  --header $d/include/clever_proto_schemas.h --json out/schema.json --table out/layout.inc
if [[ $d != . ]]; then
  for f in src/schemas.clvr src/api.clvr include/clever_proto_schemas.h; do cmp "$d/$f" "$f"; done
fi
