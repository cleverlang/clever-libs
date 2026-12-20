#!/usr/bin/env bash
# BENCHMARKS.md = bench/preamble.md + the tables of bench/report.py over the raw log.
set -euo pipefail
cd "$(dirname "$0")/.."
{ cat bench/preamble.md; echo; python3 -I bench/report.py bench/results/native.txt; } > BENCHMARKS.md
