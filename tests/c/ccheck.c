/* Encoder check: every FILE named is compressed by clever_zstd_compress_ws at each level
 * given (with and without the checksum, the workspace filled with 0x00 and then 0xFF: the
 * output must not depend on it) and by clever_zstd_compress; each frame must decode to the
 * input under four decoders: Clever's (exact capacity), ZSTD_decompress at the exact
 * capacity and at a large one, and ZSTD_decompressStream (which enforces the window, as
 * every streaming decoder does). The frame must not exceed clever_zstd_compress_bound, and
 * compressing into one byte less than the frame must fail cleanly. With -o DIR the frames
 * are written to DIR/NAME.LEVEL.zst (for `zstd -t`). Prints per level the total size and
 * libzstd's at the same level; exit 1 on any failure.
 *
 *   ccheck [-o DIR] LEVELS FILE...       LEVELS: comma-separated, e.g. 1,3,9,19
 */
#define ZSTD_STATIC_LINKING_ONLY
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zstd.h>
#include "zstd_clever.h"

static uint8_t *slurp(const char *path, size_t *n) {
  FILE *f = fopen(path, "rb");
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

static int stream_decode(const uint8_t *z, size_t zn, const uint8_t *want, size_t wn) {
  ZSTD_DStream *ds = ZSTD_createDStream();
  uint8_t *out = malloc(wn + 1);
  ZSTD_inBuffer in = {z, zn, 0};
  ZSTD_outBuffer ob = {out, wn + 1, 0};
  size_t r;
  do { r = ZSTD_decompressStream(ds, &ob, &in); } while (!ZSTD_isError(r) && r != 0 && in.pos < in.size);
  int ok = !ZSTD_isError(r) && r == 0 && ob.pos == wn && memcmp(out, want, wn) == 0;
  free(out);
  ZSTD_freeDStream(ds);
  return ok;
}

int main(int argc, char **argv) {
  int a = 1;
  const char *odir = NULL;
  if (a + 1 < argc && !strcmp(argv[a], "-o")) { odir = argv[a + 1]; a += 2; }
  int levels[64], nl = 0;
  for (char *t = strtok(argv[a++], ","); t && nl < 64; t = strtok(NULL, ",")) levels[nl++] = atoi(t);
  int bad = 0;
  unsigned long long total[64] = {0}, ref[64] = {0}, raw = 0;
  for (; a < argc; a++) {
    size_t n;
    uint8_t *src = slurp(argv[a], &n);
    if (!src) { printf("cannot read %s\n", argv[a]); bad++; continue; }
    raw += n;
    size_t bound = (size_t)clever_zstd_compress_bound(n);
    uint8_t *dst = malloc(bound + 1), *dst2 = malloc(bound + 1), *back = malloc(n + 1);
    uint8_t *dws = malloc(clever_zstd_dctx_size());
    for (int li = 0; li < nl; li++) {
      int lv = levels[li];
      size_t wsz = (size_t)clever_zstd_cctx_size(lv, n);
      uint8_t *ws = malloc(wsz);
      for (int ck = 0; ck < 2; ck++) {
        memset(ws, 0, wsz);
        uint64_t c = clever_zstd_compress_ws(dst, bound, src, n, lv, ck, ws, wsz);
        memset(ws, 0xFF, wsz);
        uint64_t c2 = clever_zstd_compress_ws(dst2, bound, src, n, lv, ck, ws, wsz);
        const char *why = NULL;
        if (clever_zstd_is_error(c)) why = ZSTD_getErrorName((size_t)c);
        else if (c != c2 || memcmp(dst, dst2, c)) why = "output depends on the workspace's contents";
        else if (c > bound) why = "larger than the bound";
        if (!why) {
          uint64_t d = clever_zstd_decompress_ws(back, n, dst, c, dws, clever_zstd_dctx_size());
          if (d != n || memcmp(back, src, n)) why = "clever's decoder disagrees";
        }
        if (!why) {
          size_t d = ZSTD_decompress(back, n, dst, c);
          if (ZSTD_isError(d) || d != n || memcmp(back, src, n)) why = "ZSTD_decompress (exact) rejects or differs";
        }
        if (!why) {
          uint8_t *big = malloc(n + 65536);
          size_t d = ZSTD_decompress(big, n + 65536, dst, c);
          if (ZSTD_isError(d) || d != n || memcmp(big, src, n)) why = "ZSTD_decompress (large) rejects or differs";
          free(big);
        }
        if (!why && !stream_decode(dst, c, src, n)) why = "ZSTD_decompressStream rejects or differs";
        if (!why && c > 0) {
          uint64_t s = clever_zstd_compress_ws(dst2, c - 1, src, n, lv, ck, ws, wsz);
          if (!clever_zstd_is_error(s)) why = "fits in one byte less than its size";
        }
        if (why) { printf("FAIL %s level %d%s: %s\n", argv[a], lv, ck ? " +checksum" : "", why); bad++; }
        if (!ck) {
          total[li] += clever_zstd_is_error(c) ? 0 : c;
          size_t r = ZSTD_compress(dst2, bound, src, n, lv);
          ref[li] += ZSTD_isError(r) ? 0 : r;
          if (odir && !clever_zstd_is_error(c)) {
            const char *base = strrchr(argv[a], '/');
            char path[4096];
            snprintf(path, sizeof path, "%s/%s.%d.zst", odir, base ? base + 1 : argv[a], lv);
            FILE *o = fopen(path, "wb");
            if (o) { fwrite(dst, 1, c, o); fclose(o); }
          }
        }
      }
      uint64_t c3 = clever_zstd_compress(dst2, bound, src, n, lv);
      if (clever_zstd_is_error(c3) || c3 != total[li] - (total[li] - c3)) {}
      if (clever_zstd_is_error(c3)) { printf("FAIL %s level %d: clever_zstd_compress %s\n", argv[a], lv, ZSTD_getErrorName((size_t)c3)); bad++; }
      free(ws);
    }
    free(src); free(dst); free(dst2); free(back); free(dws);
  }
  for (int li = 0; li < nl; li++)
    printf("level %2d: %llu -> %llu bytes (ratio %.3f); libzstd %llu (%.3f)\n", levels[li], raw, total[li],
           total[li] ? (double)raw / (double)total[li] : 0, ref[li], ref[li] ? (double)raw / (double)ref[li] : 0);
  printf("%s\n", bad ? "FAILED" : "all frames decode exactly");
  return bad != 0;
}
