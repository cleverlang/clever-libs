#!/usr/bin/env bash
set -euo pipefail

if [[ -z ${CLEVER_BIN:-} ]] && ! CLEVER_BIN=$(command -v clever); then
  CLEVER_BIN="$(cd "$(dirname "$0")/../.." && pwd)/cleverlang/.lake/build/bin/clever"
fi
exec "$CLEVER_BIN" "$@"
