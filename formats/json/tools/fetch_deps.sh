#!/usr/bin/env bash
# Fetches the pinned external dependencies into deps/ (gitignored), each into its own new
# directory: the reference libraries and the benchmark corpus. The JSONTestSuite cases the
# gate needs are vendored in tests/suite; the compiler is pinned by tools/pin_compiler.sh.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p deps
get() {  # REPO REF DIR
  [[ -d deps/$3 ]] && return 0
  mkdir -p "deps/$3.tmp"
  curl -sfL --max-time 300 "https://codeload.github.com/$1/tar.gz/$2" | tar xz -C "deps/$3.tmp" --strip-components=1
  mv "deps/$3.tmp" "deps/$3"
  echo "fetched $1 $2"
}
get simdjson/simdjson v5.2.0 simdjson
get ibireme/yyjson 0.12.0 yyjson
get simdjson/simdjson-data 4197c425e857f0ec38e89822fdd0bd9ea21f4daf simdjson-data
get nst/JSONTestSuite 1ef36fa01286573e846ac449e8683f8833c5b26a JSONTestSuite
