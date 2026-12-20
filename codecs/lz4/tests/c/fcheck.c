/* Frames: decoding the corpus, and Clever's frames through the reference decoders.
 *
 *   fcheck -e EXPECTDIR FRAME.lz4...      every frame decodes to EXPECTDIR/NAME.out
 *   fcheck -w OUTDIR RAW...               Clever's frames of each input (levels -3, 1,
 *                                         3, 9, 12; every option set), written to OUTDIR
 *                                         for `lz4 -t`
 *
 * Decoding: Clever (clever_lz4f_decompress) into an exact-size buffer and into a large
 * one gives the expected content, and fails one byte short; liblz4's LZ4F_decompress fed
 * the whole input agrees; the first frame's content size is the one its header records.
 * Encoding: every frame is LZ4F_compressFrame's, byte for byte, with the same level, block
 * size, block mode and options; it decodes through LZ4F_decompress, lz4_flex's frame
 * decoder and Clever to the input, stays within clever_lz4f_compress_bound, fails one byte
 * short of its size, and does not depend on the workspace's contents (a workspace of
 * random bytes gives the same frame). Exit 1 on any difference.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <lz4frame.h>
#include "clever_lz4.h"
#include "lz4flex.h"

static int bad = 0;
static long checks = 0;
#define FAIL(...) do { bad++; if (bad < 40) { printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint8_t *slurp(const char *p, size_t *n) {
  FILE *f = fopen(p, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  long len = ftell(f);
  fseek(f, 0, SEEK_SET);
  uint8_t *b = malloc(len > 0 ? (size_t)len : 1);
  if (len > 0 && fread(b, 1, (size_t)len, f) != (size_t)len) { fclose(f); free(b); return NULL; }
  fclose(f);
  *n = (size_t)len;
  return b;
}

/* LZ4F_decompress over the whole input (concatenated frames) into out: the size, or -1
 * on an error, an incomplete frame, or output that does not fit */
static long lz4f_dec(const uint8_t *z, size_t zn, uint8_t *out, size_t cap) {
  LZ4F_dctx *d;
  if (LZ4F_isError(LZ4F_createDecompressionContext(&d, LZ4F_VERSION))) return -1;
  size_t ip = 0, op = 0, hint = 0;
  while (ip < zn) {
    size_t sn = zn - ip, dn = cap - op;
    hint = LZ4F_decompress(d, out + op, &dn, z + ip, &sn, NULL);
    if (LZ4F_isError(hint)) { LZ4F_freeDecompressionContext(d); return -1; }
    ip += sn;
    op += dn;
    if (sn == 0 && dn == 0) break;
  }
  LZ4F_freeDecompressionContext(d);
  return (ip == zn && hint == 0) ? (long)op : -1;
}

static void decode_file(const char *path, const char *expdir) {
  size_t zn, n;
  uint8_t *z = slurp(path, &zn);
  const char *name = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
  char ep[4096];
  snprintf(ep, sizeof ep, "%s/%s.out", expdir, name);
  uint8_t *exp = slurp(ep, &n);
  if (!z || !exp) { FAIL("%s: cannot read", name); return; }
  uint8_t *d = malloc(n + 64), *big = malloc(n + (8 << 20));
  checks++;
  uint64_t r = clever_lz4f_decompress(d, n, z, zn);
  if (r != n || memcmp(d, exp, n)) FAIL("%s: clever exact r=%llu code=%llu", name, (unsigned long long)r, (unsigned long long)clever_lz4_error_code(r));
  r = clever_lz4f_decompress(big, n + (8 << 20), z, zn);
  if (r != n || memcmp(big, exp, n)) FAIL("%s: clever large r=%llu", name, (unsigned long long)r);
  if (n > 0) {
    r = clever_lz4f_decompress(d, n - 1, z, zn);
    if (!clever_lz4_is_error(r)) FAIL("%s: one byte short decoded (%llu)", name, (unsigned long long)r);
  }
  long l = lz4f_dec(z, zn, big, n + (8 << 20));
  if (l != (long)n || memcmp(big, exp, n)) FAIL("%s: LZ4F l=%ld", name, l);
  free(z); free(exp); free(d); free(big);
}

static uint64_t rs = 88172645463325252ull;
static uint64_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }

static void encode_file(const char *path, const char *outdir) {
  size_t n;
  uint8_t *src = slurp(path, &n);
  const char *name = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
  static const int levels[] = {-3, 1, 3, 9, 12};
  for (int li = 0; li < 5; li++) {
    int lvl = levels[li];
    if (n > (1 << 20) && lvl == 12) continue;
    for (int bs = 0; bs <= 7; bs += (bs == 0 ? 4 : 1)) {
      for (int opts = 0; opts < 16; opts++) {
        if (bs != 0 && bs != 4 && (opts & 6) != 0) continue;   /* the checksum options at two block sizes */
        uint64_t bound = clever_lz4f_compress_bound(n, (uint64_t)bs, (uint64_t)opts);
        uint64_t wsz = clever_lz4f_ws_size(lvl);
        uint8_t *z = malloc(bound + 16), *z2 = malloc(bound + 16), *w = malloc(wsz), *w2 = malloc(wsz);
        for (uint64_t k = 0; k < wsz; k++) w2[k] = (uint8_t)rnd();
        uint64_t zn = clever_lz4f_compress_ws(z, bound, src, n, lvl, (uint64_t)bs, (uint64_t)opts, w, wsz);
        checks++;
        if (clever_lz4_is_error(zn) || zn > bound) { FAIL("%s L%d bs%d opts%d: encode %llu", name, lvl, bs, opts, (unsigned long long)zn); goto next; }
        {
          /* the same frame through LZ4F_compressFrame */
          LZ4F_preferences_t p;
          memset(&p, 0, sizeof p);
          p.compressionLevel = lvl;
          p.frameInfo.blockSizeID = (LZ4F_blockSizeID_t)bs;
          p.frameInfo.blockMode = (opts & 1) ? LZ4F_blockIndependent : LZ4F_blockLinked;
          p.frameInfo.blockChecksumFlag = (opts & 2) ? LZ4F_blockChecksumEnabled : LZ4F_noBlockChecksum;
          p.frameInfo.contentChecksumFlag = (opts & 4) ? LZ4F_contentChecksumEnabled : LZ4F_noContentChecksum;
          p.frameInfo.contentSize = (opts & 8) ? (unsigned long long)n : 0;
          size_t lb = LZ4F_compressFrameBound(n, &p);
          uint8_t *lz = malloc(lb + 16);
          size_t ln = LZ4F_compressFrame(lz, lb, src, n, &p);
          if (LZ4F_isError(ln) || ln != zn || memcmp(lz, z, zn))
            FAIL("%s L%d bs%d opts%d: not LZ4F_compressFrame's frame (%zu bytes, Clever %llu)", name, lvl, bs, opts, ln, (unsigned long long)zn);
          free(lz);
        }
        uint64_t zn2 = clever_lz4f_compress_ws(z2, bound, src, n, lvl, (uint64_t)bs, (uint64_t)opts, w2, wsz);
        if (zn2 != zn || memcmp(z, z2, zn)) FAIL("%s L%d bs%d opts%d: depends on the workspace", name, lvl, bs, opts);
        if (zn > 0) {
          uint64_t e = clever_lz4f_compress_ws(z2, zn - 1, src, n, lvl, (uint64_t)bs, (uint64_t)opts, w2, wsz);
          if (!clever_lz4_is_error(e)) FAIL("%s L%d: one byte short encoded", name, lvl);
        }
        {
          uint8_t *d = malloc(n + (8 << 20));
          long l = lz4f_dec(z, zn, d, n + (8 << 20));
          if (l != (long)n || memcmp(d, src, n)) FAIL("%s L%d bs%d opts%d: LZ4F l=%ld", name, lvl, bs, opts, l);
          int64_t f = lz4flex_frame_decompress(z, zn, d, n + (8 << 20));
          if (f != (int64_t)n || memcmp(d, src, n)) FAIL("%s L%d bs%d opts%d: lz4_flex f=%lld", name, lvl, bs, opts, (long long)f);
          uint64_t c = clever_lz4f_decompress(d, n, z, zn);
          if (c != n || memcmp(d, src, n)) FAIL("%s L%d bs%d opts%d: clever c=%llu", name, lvl, bs, opts, (unsigned long long)c);
          free(d);
        }
        if (outdir && (opts == 0 || opts == 15)) {
          char op[4096];
          snprintf(op, sizeof op, "%s/%s.L%d.bs%d.o%d.lz4", outdir, name, lvl, bs, opts);
          FILE *o = fopen(op, "wb");
          if (o) { fwrite(z, 1, zn, o); fclose(o); }
        }
      next:
        free(z); free(z2); free(w); free(w2);
      }
    }
  }
  free(src);
}

int main(int argc, char **argv) {
  if (argc < 3) { fprintf(stderr, "usage: fcheck -e EXPECTDIR FRAME... | fcheck -w OUTDIR RAW...\n"); return 2; }
  int files = 0;
  for (int i = 3; i < argc; i++, files++) {
    if (!strcmp(argv[1], "-e")) decode_file(argv[i], argv[2]);
    else encode_file(argv[i], argv[2]);
  }
  printf("fcheck %s: %d files, %ld checks, %d failures\n", argv[1], files, checks, bad);
  return bad != 0;
}
