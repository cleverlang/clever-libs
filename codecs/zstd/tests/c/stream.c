// Differential tests only. All codec calls use the public generated ABI.
#define ZDICT_STATIC_LINKING_ONLY
#include <zdict.h>
#include <zstd.h>
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "zstd_clever.h"

#define OK(n) do { size_t result = (n); if (ZSTD_isError(result)) { \
  fprintf(stderr, "line %d: %s\n", __LINE__, ZSTD_getErrorName(result)); abort(); } } while (0)
#define N 700031
#define CAP (11*1024*1024)
static uint8_t plain[CAP], wire[CAP], out[CAP], dict[16384];
static size_t ds, dd, dw;
static uint8_t *stream, *prepared, *ws;
static unsigned seed = 137, encodes, decodes, pairs;
static unsigned rnd(void) { seed = seed * 1664525u + 1013904223u; return seed >> 8; }
static size_t min(size_t a, size_t b) { return a < b ? a : b; }
static size_t chunk(size_t step) { return step ? step : 1 + rnd() % 8192; }

static void decode(const uint8_t *d, size_t dn, size_t z, size_t n, size_t step, int frames) {
  OK(clever_zstd_dstream_init(stream, ds, d, dn));
  size_t i = 0, o = 0;
  while (frames) {
    uint64_t in, made;
    size_t take = min(z-i, chunk(step)), room = min(n-o, chunk(step));
    size_t r = clever_zstd_decompress_stream(stream, ds, out+o, room, wire+i, take, &in, &made);
    OK(r);
    assert(in <= take && made <= room && (in || made || !r));
    i += in; o += made;
    if (!r) --frames;
  }
  assert(i == z && o == n && !memcmp(plain, out, n));
  decodes++;
}

static void encode(const uint8_t *d, size_t dn, size_t n, size_t step, int check) {
  size_t cs = clever_zstd_cstream_size(3);
  uint8_t *s = malloc(cs);
  if (dn) OK(clever_zstd_cstream_init_using_dict(s, cs, 3, check, d, dn));
  else OK(clever_zstd_cstream_init(s, cs, 3, check));
  size_t i = 0, o = 0;
  for (int phase = 0; phase < 2; phase++) {
    size_t stop = phase ? n : n/3;
    while (i < stop) {
      uint64_t in, made;
      size_t take = min(stop-i, chunk(step)), room = min(CAP-o, chunk(step));
      size_t r = clever_zstd_compress_stream(s, cs, wire+o, room, plain+i, take, &in, &made);
      OK(r);
      assert(r && in <= take && made <= room && (in || made));
      i += in; o += made;
    }
    size_t r;
    do {
      uint64_t made;
      size_t room = min(CAP-o, chunk(step));
      r = phase ? clever_zstd_end_stream(s, cs, wire+o, room, &made)
                : clever_zstd_flush_stream(s, cs, wire+o, room, &made);
      OK(r);
      assert(made <= room && (made || !r));
      o += made;
    } while (r);
  }
  free(s);
  assert(ZSTD_getFrameContentSize(wire,o) == ZSTD_CONTENTSIZE_UNKNOWN);
  assert(!!(wire[4]&4) == check);
  ZSTD_DCtx *ctx = ZSTD_createDCtx();
  size_t got = dn ? ZSTD_decompress_usingDict(ctx,out,n,wire,o,d,dn) : ZSTD_decompress(out,n,wire,o);
  OK(got);
  assert(got == n && !memcmp(plain,out,n));
  OK(ZSTD_DCtx_reset(ctx,ZSTD_reset_session_and_parameters));
  OK(ZSTD_DCtx_loadDictionary(ctx,d,dn));
  ZSTD_inBuffer input = {wire,o,0};
  ZSTD_outBuffer output = {out,n,0};
  size_t hint;
  do {
    hint = ZSTD_decompressStream(ctx,&output,&input);
    OK(hint);
  } while (hint);
  assert(input.pos == o && output.pos == n && !memcmp(plain,out,n));
  ZSTD_freeDCtx(ctx);
  decode(d,dn,o,n,step,1);
  encodes++;
}

static void dictionary(const uint8_t *d, size_t dn, size_t n, int level) {
  unsigned id = ZSTD_getDictID_fromDict(d,dn);
  assert(clever_zstd_get_dict_id_from_dict(d,dn) == id);
  OK(clever_zstd_ddict_init(prepared,dd,d,dn));
  ZSTD_CCtx *c = ZSTD_createCCtx();
  ZSTD_DCtx *dc = ZSTD_createDCtx();
  size_t z = ZSTD_compress_usingDict(c,wire,CAP,plain,n,d,dn,level);
  OK(z);
  assert(clever_zstd_get_dict_id_from_frame(wire,z) == id);
  size_t got = clever_zstd_decompress_using_dict(out,n,wire,z,d,dn,ws,dw);
  OK(got);
  assert(got == n && !memcmp(out,plain,n));
  memset(out,0,n);
  got = clever_zstd_decompress_using_ddict(out,n,wire,z,prepared,dd,ws,dw);
  OK(got);
  assert(got == n && !memcmp(out,plain,n));
  decode(d,dn,z,n,7,1);
  size_t cw = clever_zstd_cctx_size(level,n);
  uint8_t *mem = malloc(cw);
  z = clever_zstd_compress_using_dict(wire,clever_zstd_compress_bound(n),plain,n,d,dn,level,1,mem,cw);
  OK(z);
  assert(ZSTD_getDictID_fromFrame(wire,z) == id);
  got = ZSTD_decompress_usingDict(dc,out,n,wire,z,d,dn);
  OK(got);
  assert(got == n && !memcmp(out,plain,n));
  if (id) {
    uint64_t in, made;
    OK(clever_zstd_dstream_init(stream,ds,NULL,0));
    assert(clever_zstd_error_code(clever_zstd_decompress_stream(stream,ds,out,n,wire,z,&in,&made)) == 32);
    assert(clever_zstd_error_code(clever_zstd_decompress_ws(out,n,wire,z,ws,dw)) == 32);
    wire[(wire[4] & 32) ? 5 : 6] ^= 1;
    assert(clever_zstd_error_code(clever_zstd_decompress_using_ddict(out,n,wire,z,prepared,dd,ws,dw)) == 32);
    assert(clever_zstd_error_code(clever_zstd_decompress_using_dict(out,n,wire,z,d,dn,ws,dw)) == 32);
    wire[(wire[4] & 32) ? 5 : 6] ^= 1;
  }
  if (n == 4096) assert(z < 100);
  free(mem);
  ZSTD_freeCCtx(c);
  ZSTD_freeDCtx(dc);
  pairs++;
}

int main(void) {
  ds = clever_zstd_dstream_size(); stream = malloc(ds);
  dw = clever_zstd_dctx_size(); ws = malloc(dw);
  dd = clever_zstd_ddict_size(); prepared = malloc(dd);
  assert(stream && ws && prepared);
  size_t sizes[1024];
  for (int i=0; i<1024; i++) {
    sizes[i] = 256;
    for (int j=0; j<256; j++) plain[256*i+j] = (j%5) ? (j+i%31)%128 : rnd();
  }
  size_t dn = ZDICT_trainFromBuffer(dict,sizeof dict,plain,sizes,1024);
  assert(!ZDICT_isError(dn) && dn > 8192);
  size_t header = ZDICT_getDictHeaderSize(dict,dn);
  assert(!ZDICT_isError(header));
  for (size_t cut=4; cut<=header; cut++)
    assert(clever_zstd_error_code(clever_zstd_ddict_init(prepared,dd,dict,cut)) == 30);
  uint8_t broken[sizeof dict];
  memcpy(broken,dict,dn);
  memset(broken+header-12,0,4);
  assert(clever_zstd_error_code(clever_zstd_ddict_init(prepared,dd,broken,dn)) == 30);
  assert(clever_zstd_error_code(clever_zstd_dstream_init(stream,ds,broken,dn)) == 30);
  memcpy(broken,dict,dn);
  broken[8] = 0;  // empty FSE-coded Huffman weights
  assert(clever_zstd_error_code(clever_zstd_ddict_init(prepared,dd,broken,dn)) == 30);
  size_t cw = clever_zstd_cctx_size(3,256);
  uint8_t *mem = malloc(cw);
  assert(clever_zstd_error_code(clever_zstd_compress_using_dict(wire,CAP,plain,256,broken,dn,3,0,mem,cw)) == 30);
  free(mem);
  assert(clever_zstd_error_code(clever_zstd_dstream_init(stream,ds-1,NULL,0)) == 66);
  assert(clever_zstd_error_code(clever_zstd_cstream_init(stream,clever_zstd_cstream_size(3)-1,3,0)) == 66);
  // Short training samples give the reference encoder a reason to reuse
  // the dictionary entropy tables instead of sending new ones.
  for (size_t k=1; k<=32; k++) {
    plain[k*5] ^= k;
    dictionary(dict,dn,100+k*9,3);
  }
  for (int f=0; f<2; f++) {
    const uint8_t *d = f ? dict : dict+header;
    size_t len = f ? dn : dn-header;
    for (size_t i=0; i<N; i++) plain[i] = dict[dn-1024+i%1024];
    dictionary(d,len,4096,3);
    if (f) {
      // Set rep[1] to 1024 so a zero-literal match uses repeat code 1.
      memcpy(broken,dict,dn);
      uint32_t rep = 1024;
      memcpy(broken+header-8,&rep,sizeof rep);
      dictionary(broken,len,4096,5);
    }
    for (size_t i=1024; i<N; i++) plain[i] = dict[header+rnd()%(dn-header)]%54;
    dictionary(d,len,N,1);
    dictionary(d,len,N,12);
    encode(d,len,N,63,1);
  }
  size_t steps[] = {1,7,63,4096,0};
  for (size_t i=0; i<N; i++) plain[i] = i<180013 ? rnd() : plain[i-180013];
  memcpy(plain+N,plain,N);
  for (int k=0; k<5; k++) {
    size_t step = steps[k];
    ZSTD_CCtx *c = ZSTD_createCCtx();
    OK(ZSTD_CCtx_setParameter(c,ZSTD_c_checksumFlag,1));
    OK(ZSTD_CCtx_setParameter(c,ZSTD_c_contentSizeFlag,0));
    size_t z = ZSTD_compress2(c,wire,CAP,plain,N);
    OK(z);
    wire[z-1] ^= 1;
    uint64_t in,made;
    OK(clever_zstd_dstream_init(stream,ds,NULL,0));
    assert(clever_zstd_error_code(clever_zstd_decompress_stream(stream,ds,out,N,wire,z,&in,&made)) == 22);
    wire[z-1] ^= 1;
    const uint8_t skip[] = {0x50,0x2a,0x4d,0x18,3,0,0,0,9,8,7};
    memcpy(wire+z,skip,sizeof skip);
    z += sizeof skip;
    size_t second = ZSTD_compress(wire+z,CAP-z,plain,N,5);
    OK(second);
    decode(NULL,0,z+second,2*N,step,3);
    ZSTD_freeCCtx(c);
    encode(NULL,0,N,step,0);
    encode(NULL,0,N,step,1);
  }
  encode(NULL,0,0,1,1);
  // Force compaction, then repeat matches from before the slide.
  const size_t large = 10*1024*1024;
  for (size_t i=N; i<large; i++) plain[i] = plain[i-180013];
  size_t z = ZSTD_compress(wire,CAP,plain,large,3);
  OK(z);
  decode(NULL,0,z,large,0,1);
  free(stream); free(ws); free(prepared);
  printf("libzstd %s: %u dictionary pairs, %u stream encodes, %u stream decodes, %zu truncated dictionaries\n",
         ZSTD_versionString(), pairs,encodes,decodes,header-3);
}
