#!/usr/bin/env bash
# `clever spec-mutate` over the engine functions the laws speak about: plants bugs in them and
# counts how many the laws refute (on random inputs: a survivor may still be refuted by the
# proof, which the summary cannot see).
#   tools/specmutate.sh > out/specmutate.log
set -uo pipefail
cd "$(dirname "$0")/.."
for f in mp64Len mp64Byte mpintOk mpintLen strNext padLen frameLenOk framePadOk framePayload phaseNext seqNext seqUsable maySend pick3 winAdd winTake winRoom chWord nameByteOk nameLenOk clampMax b64Value bswap32 lenSeal lenOpen qrs polyCanon polyFold feSelect; do
  tools/clever.sh spec-mutate src/laws.clvr --fn "ssh::$f" --max 60 2>&1 | grep -E '^function|mutants [0-9]+:|SURVIVED' | sed -E 's/^function /== /' | tr '\n' ' ' | sed 's/$/\n/'
done
