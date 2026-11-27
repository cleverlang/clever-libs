#!/usr/bin/env bash
# `clever spec-mutate` over the engine functions the laws speak about: plants bugs in them and
# counts how many the laws refute (on random inputs: a survivor may still be refuted by the
# proof, which the summary cannot see).
#   tools/specmutate.sh > out/specmutate.log
set -uo pipefail
cd "$(dirname "$0")/.."
for f in rpFresh rpNext rpEnters rpTooOld rpIndex rpBit msgKind paddedLen ipLen taiAfter ageMs b2sG b2sParam qrs qrs2 polyCanon polyFold slotAt slotKey feSelect; do
  tools/clever.sh spec-mutate src/laws.clvr --fn "wg::$f" --max 60 2>&1 | grep -E '^function|mutants [0-9]+:|SURVIVED' | sed -E 's/^function /== /' | tr '\n' ' ' | sed 's/$/\n/'
done
