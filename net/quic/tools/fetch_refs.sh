#!/usr/bin/env bash
# The references, pinned and checked, into out/ref/ (the repository's only network step besides
# cargo's, whose home is out/cargo-home):
#   rfc9000.txt .. rfc9204.txt   the RFC Editor's texts (vectors and tables are read from them)
#   quiche                       quiche 0.30.1 from crates.io, then `sed` on visibility only:
#                                `mod x;` to `pub mod x;` and `pub(crate)` to `pub` in the files
#                                named below, so that the harness can call the packet, frame,
#                                crypto and recovery layers directly. No other byte changes.
#   tools/fetch_refs.sh [quiche|ngtcp2|all]
set -euo pipefail
cd "$(dirname "$0")/.."
what=${1:-quiche}
R=out/ref
mkdir -p $R/dl
for r in 9000 9001 9002 9114 9204; do
  [[ -s $R/rfc$r.txt ]] || curl -sSfL -o $R/rfc$r.txt https://www.rfc-editor.org/rfc/rfc$r.txt
done
if [[ $what == quiche || $what == all ]]; then
  f=$R/dl/quiche-0.30.1.crate
  [[ -s $f ]] || curl -sSfL -o $f https://static.crates.io/crates/quiche/quiche-0.30.1.crate
  echo "8ba5af7b73277657f07f47615a3440f6920bf1b747fecd7ca5e9957ff77c5b98  $f" | shasum -a 256 -c - > /dev/null
  if [[ ! -f $R/quiche/.patched ]]; then
    rm -rf $R/quiche; mkdir -p $R/quiche
    tar -xzf $f -C $R/quiche --strip-components 1
    q=$R/quiche/src
    sed -i '' -E 's/^mod (crypto|frame|packet|ranges|range_buf|recovery|stream|buffers);/pub mod \1;/' $q/lib.rs
    sed -i '' -E 's/pub\((crate|super)\)/pub/' $q/packet.rs $q/frame.rs $q/crypto/mod.rs $q/crypto/boringssl.rs $q/ranges.rs \
      $q/range_buf.rs $q/recovery/mod.rs $q/recovery/rtt.rs
    sed -i '' -E 's/^mod (encoder|decoder|static_table);/pub mod \1;/' $q/h3/qpack/mod.rs
    sed -i '' -E 's/^mod (qpack|frame);/pub mod \1;/' $q/h3/mod.rs
    touch $R/quiche/.patched
  fi
  echo "quiche 0.30.1: $R/quiche"
fi
if [[ $what == ngtcp2 || $what == all ]]; then
  for p in "ngtcp2 1.26.0 85174d674e7f8fd911a827c6e483fd417b21b1f54d7853dac464cee446c8d35f" \
           "nghttp3 1.19.0 0dc9a55d38ca04c282524bfecdc5e31d393a4bb430200263dd06a87801a150af"; do
    set -- $p
    f=$R/dl/$1-$2.tar.gz
    [[ -s $f ]] || curl -sSfL -o $f https://github.com/ngtcp2/$1/releases/download/v$2/$1-$2.tar.gz
    [[ -d $R/$1 ]] || { mkdir -p $R/$1; tar -xzf $f -C $R/$1 --strip-components 1; }
    echo "$3  $f" | shasum -a 256 -c - > /dev/null
    echo "$1 $2: $R/$1"
  done
fi
