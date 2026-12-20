#!/usr/bin/env bash
# bench/ab/build_d.sh OUT A.c B.c ...: one binary decompressing with each Clever build (C from `clever c`) and libzstd, alternating; run it as OUT ROUNDS MS FRAME.zst...

# mkn.sh OUT V0.c V1.c ... : build the N-variant bench (missing slots alias V0)
set -e
D=$(cd "$(dirname "$0")" && pwd)
out=$1; shift
n=$#; objs=()
for i in 0 1 2 3 4 5; do
  if (( i < n )); then src=${@:$((i+1)):1}
    R=""; for s in cctx_size compress compress_bound compress_ws decompress error_code get_frame_content_size is_error dctx_size decompress_ws; do R+=" -Dclever_zstd_$s=V${i}_$s"; done
    R+=" -DV${i}_dctx_size=V${i}_dsz -DV${i}_decompress_ws=V${i}_dws"
    clang -O3 -mcpu=native -w -c "$src" -Dclever_zstd_dctx_size=V${i}_dsz -Dclever_zstd_decompress_ws=V${i}_dws $(for s in cctx_size compress compress_bound compress_ws decompress error_code get_frame_content_size is_error; do echo -n " -Dclever_zstd_$s=V${i}_$s"; done) -o $out.$i.o &
    objs+=($out.$i.o)
  fi
done
wait
stub=$out.stub.c; echo "#include <stdint.h>" > $stub
for i in 0 1 2 3 4 5; do (( i < n )) || echo "uint64_t V0_dws(); uint64_t V0_dsz(); uint64_t V${i}_dws(uint8_t*a,uint64_t b,const uint8_t*c,uint64_t d,uint8_t*e,uint64_t f){return ((uint64_t(*)(uint8_t*,uint64_t,const uint8_t*,uint64_t,uint8_t*,uint64_t))V0_dws)(a,b,c,d,e,f);} uint64_t V${i}_dsz(void){return ((uint64_t(*)(void))V0_dsz)();}" >> $stub; done
clang -O3 -mcpu=native -w -DNVAR=$n -I/opt/homebrew/include $D/abn.c "${objs[@]}" $stub -L/opt/homebrew/lib -lzstd -o $out
