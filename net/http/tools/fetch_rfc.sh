#!/usr/bin/env bash
# The RFC text the tables are generated from (tools/gen_tables.py) and the HPACK test vectors
# are extracted from (tests/rfc_vectors.py): RFC 7541 from the RFC Editor, into out/rfc/.
# The gate uses it when present; nothing in the repository depends on the network.
#   tools/fetch_rfc.sh
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p out/rfc
[[ -s out/rfc/rfc7541.txt ]] || curl -sSfL -o out/rfc/rfc7541.txt https://www.rfc-editor.org/rfc/rfc7541.txt
shasum -a 256 out/rfc/rfc7541.txt
