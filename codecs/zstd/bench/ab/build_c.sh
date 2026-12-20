#!/usr/bin/env bash
# bench/ab/build_c.sh OUT A.c B.c ...: the same for compression; run it as OUT ROUNDS MS LEVELS INPUT...

set -e
D=$(cd "$(dirname "$0")" && pwd)
out=$1; shift; n=$#; objs=(); i=0
for src in "$@"; do
  clang -O3 -mcpu=native -w -c "$src" -Dclever_zstd_compress_ws=V${i}_cws -Dclever_zstd_cctx_size=V${i}_cs $(for s in compress compress_bound decompress error_code get_frame_content_size is_error dctx_size decompress_ws; do echo -n " -Dclever_zstd_$s=V${i}_$s"; done) -o $out.$i.o &
  objs+=($out.$i.o); i=$((i+1)); done; wait
stub=$out.stub.c; echo "#include <stdint.h>" > $stub
for j in 0 1 2 3 4 5; do (( j < n )) || echo "uint64_t V${j}_cws(){return 0;} uint64_t V${j}_cs(){return 0;}" >> $stub; done
clang -O3 -mcpu=native -w -DNVAR=$n -I/opt/homebrew/include $D/abc.c "${objs[@]}" $stub -L/opt/homebrew/lib -lzstd -o $out
