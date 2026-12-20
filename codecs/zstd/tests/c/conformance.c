// The same public-ABI tests run under ASan/UBSan and as a Wasm client of each codec.
#include "zstd_clever.h"

#ifdef __wasm__
extern void fail(int line);
#else
#include <stdio.h>
#include <stdlib.h>
static void fail(int line) {
  fprintf(stderr, "conformance.c:%d failed\n", line);
  abort();
}
#endif
#define CHECK(expr) do { if (!(expr)) fail(__LINE__); } while (0)
#define ERROR(code) (0ULL - (code))
#define N (524288 + 16)
static uint8_t wire[N + 256], plain[N], out[N], dict[1048577];
static uint8_t state[11 << 20], dd[2 << 20], ws[2 << 20];
static uint64_t ds, cs, dw, dn, cw;
static unsigned cases;

static unsigned digit(char c) { return c <= '9' ? c - '0' : c - 'a' + 10; }
static unsigned hex(uint8_t *p, const char *s) {
  unsigned n = 0;
  while (*s) {
    p[n++] = 16 * digit(s[0]) + digit(s[1]);
    s += 2;
  }
  return n;
}

static void checkOutput(unsigned n) {
  for (unsigned i = 0; i < n; ++i) {
    CHECK(out[i] == plain[i]);
    out[i] = 0;
  }
}

// For a truncated skippable frame the stream returns the missing payload length.
static void decode(unsigned size, unsigned d, uint64_t want) {
  uint64_t used, made;
  uint64_t r = d ? clever_zstd_decompress_using_dict(out,N,wire,size,dict,d,ws,dw)
                 : clever_zstd_decompress_ws(out,N,wire,size,ws,dw);
  CHECK(r == want);
  if (want <= N) checkOutput(want);
  CHECK(!clever_zstd_ddict_init(dd,dn,dict,d));
  CHECK(clever_zstd_decompress_using_ddict(out,N,wire,size,dd,dn,ws,dw) == want);
  if (want <= N) checkOutput(want);
  CHECK(!clever_zstd_dstream_init(state,ds,dict,d));
  r = clever_zstd_decompress_stream(state,ds,out,N,wire,size,&used,&made);
  if (want == ERROR(72)) {
    CHECK(used == size && !made && r == (0xffffff00ULL | wire[4]));
  } else if (want > N) {
    CHECK(r == want);
  } else {
    CHECK(!r && used == size && made == want);
    checkOutput(want);
  }
  ++cases;
}

static void badDict(unsigned d) {
  CHECK(clever_zstd_ddict_init(dd,dn,dict,d) == ERROR(30));
  CHECK(clever_zstd_dstream_init(state,ds,dict,d) == ERROR(30));
  CHECK(clever_zstd_cstream_init_using_dict(state,cs,3,0,dict,d) == ERROR(30));
  CHECK(clever_zstd_compress_using_dict(wire,sizeof wire,plain,64,dict,d,3,0,ws,cw) == ERROR(30));
  ++cases;
}

static void exact(unsigned n, unsigned d, unsigned size) {
  for (unsigned cap = 0; cap <= size; ++cap) {
    wire[cap] = 0xaa;
    uint64_t r = d ? clever_zstd_compress_using_dict(wire,cap,plain,n,dict,d,3,0,ws,cw)
                   : clever_zstd_compress_ws(wire,cap,plain,n,3,0,ws,cw);
    CHECK(r == (cap == size ? size : ERROR(70)));
    CHECK(wire[cap] == 0xaa);
  }
  decode(size,d,n);
}

#define TAIL "103f103f0100000004000000080000006162636465666768"
#define TABLES "8010103f" TAIL
#define HEADER "37a430ec01000000"

int conformance(void) {
  ds = clever_zstd_dstream_size();
  cs = clever_zstd_cstream_size(3);
  dw = clever_zstd_dctx_size();
  dn = clever_zstd_ddict_size();
  cw = clever_zstd_cctx_size(3,N);
  CHECK(ds + 1 <= sizeof state && cs <= sizeof state && dn + 1 <= sizeof dd);
  CHECK(dw <= sizeof ws && cw <= sizeof ws);

  // #1-3. Count literals before each match. Only the dictionary can exceed the window.
  hex(dict,"6162636465666768");
  for (unsigned i = 0; i < 1084; ++i) plain[i] = 'A';
  plain[1024] = 'h';
  decode(hex(wire,"28b52ffd000002200041450000000154000a000404"),8,1027);
  decode(hex(wire,"28b52ffd0000fa1f00415500001042420154020a000504"),8,ERROR(20));
  // One fewer RLE byte leaves the dictionary available after the two literals.
  plain[1022] = plain[1023] = 'B';
  plain[1024] = 'g';
  plain[1025] = 'h';
  decode(hex(wire,"28b52ffd0000f21f00415500001042420154020a000504"),8,1027);
  for (unsigned i = 1022; i < 1026; ++i) plain[i] = 'A';
  decode(hex(wire,"28b52ffd00000220004108000042450000000154000a000404"),0,ERROR(20));
  decode(hex(wire,"28b52ffd0000022000414d000008420154010a000404"),0,ERROR(20));
  // Twenty length-3 sequences enter execSeqFast. First offset 1023 or 1024, then 1023.
  decode(hex(wire,"28b52ffd000002200041050100001454000a000208208000020820800002082080000208208000020820800001"),0,1084);
  decode(hex(wire,"28b52ffd000002200041050100001454000a000208208000020820800002082080000208208000020820c00001"),0,ERROR(20));

  // #4. Preserve the query sentinel but verify the explicit field.
  unsigned z = hex(wire,"28b52ffdc000ffffffffffffffff010000");
  CHECK(clever_zstd_get_frame_content_size(wire,z) == UINT64_MAX);
  decode(z,0,ERROR(20));
  wire[6] = 0xfe;
  decode(z,0,ERROR(20));

  // #5-8. Test entropy descriptions in both frames and formatted dictionaries.
  decode(hex(wire,"28b52ffd00006d00001240028b1123456789ab001000"),0,ERROR(20));
  badDict(hex(dict,HEADER "8b1123456789ab103f" TAIL));
  decode(hex(wire,"28b52ffd00004d00000841016401f0030020"),0,ERROR(20));
  badDict(hex(dict,HEADER "8010f003" TAIL));
  // Normalized counts -1 and 31 populate two symbols.
  unsigned dlen = hex(dict,HEADER "8010007e" TAIL);
  CHECK(!clever_zstd_ddict_init(dd,dn,dict,dlen));
  ++cases;
  badDict(hex(dict,"37a430ec00000000" TABLES));
  hex(dict,"6162636465666768");
  for (unsigned i = 0; i < 64; ++i) plain[i] = "abcd"[i%4];
  for (unsigned d = 1; d < 8; ++d) badDict(d);

  // #9. Replay the old final block after 512 KiB of RLE history.
  decode(hex(wire,"28b52ffd0048" "02001041020010410200104102001041" "4d000000015400130d030008"),0,ERROR(20));
  for (unsigned i = 0; i < N; ++i) plain[i] = 'Z';
  for (unsigned i = 0; i < 16; ++i) plain[i] = plain[N-16+i] = "abcdefghijklmnop"[i];
  hex(dict,"3031323334353637");
  uint64_t n = clever_zstd_compress_using_dict(wire,sizeof wire,plain,N,dict,8,3,0,ws,cw);
  CHECK(n <= sizeof wire);
  decode(n,8,N);
  uint64_t used, made;
  CHECK(!clever_zstd_cstream_init(state,cs,3,0));
  n = clever_zstd_compress_stream(state,cs,wire,sizeof wire,plain,N,&used,&made);
  CHECK(!clever_zstd_is_error(n) && used == N && made <= sizeof wire);
  CHECK(!clever_zstd_end_stream(state,cs,wire+made,sizeof wire-made,&n));
  CHECK(n <= sizeof wire-made);
  decode(made+n,0,N);

  // #10-12. Exact fits, the first formerly capped skip size, oversized compressed block.
  exact(0,0,9);
  hex(plain,"68656c6c6f");
  exact(5,0,14);
  CHECK(clever_zstd_compress_ws(wire,22,plain,5,3,0,ws,cw) == 14);
  exact(5,hex(dict,HEADER TABLES),18);
  z = hex(wire,"502a4d18f8ffffff");
  for (unsigned i = 0xf8; i <= 0xff; ++i) {
    wire[4] = i;
    decode(z,0,ERROR(72));
  }
  z = hex(wire,"28b52ffd00000d2000");
  for (unsigned i = 0; i < 1025; ++i) wire[z+i] = 0;
  decode(z+1025,0,ERROR(20));

  // #14. Only the prepared dictionary's capacity grows with its buffer.
  dict[0] = 0;  // raw content, no formatted header
  CHECK(!clever_zstd_ddict_init(dd,dn+1,dict,sizeof dict));
  CHECK(clever_zstd_dstream_init(state,ds+1,dict,sizeof dict) == ERROR(66));
  ++cases;
  return cases;
}

#ifndef __wasm__
int main(void) {
  printf("conformance: %d cases passed\n", conformance());
  return 0;
}
#endif
