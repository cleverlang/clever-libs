#!/usr/bin/env bash
# The 100,000-password differential campaign against zxcvbn 4.4.2 (README.md, "Tests"): two
# halves of 50,000, each under the host lock on its own (about three minutes each): the first
# starts with zxcvbn's 10,000 top passwords verbatim, the rest are tests/diff.mjs's generated
# passwords (other seeds than the gate's). Prints each half's summary line.
#   tests/campaign.sh [WASM]   (default out/dist/clever_passwd.wasm)
set -euo pipefail
cd "$(dirname "$0")/.."
w=${1:-out/dist/clever_passwd.wasm}
tools/heavy.sh env COMMON=10000 node tests/diff.mjs "$w" 50000 1001 | tail -6
tools/heavy.sh node tests/diff.mjs "$w" 50000 2002 | tail -6
