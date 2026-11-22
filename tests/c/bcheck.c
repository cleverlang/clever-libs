/* Blocks: every input through every encoder and decoder.
 *
 *   bcheck [-q] RAW...
 *
 * For each input:
 *  - Clever's fast compressor (clever_lz4_compress_fast_ws) at accelerations 1, 2, 7, 17
 *    and 65537 gives liblz4's LZ4_compress_fast_extState bytes, at capacity
 *    compressBound, at exactly the block's size, and fails one byte short exactly when
 *    liblz4 does;
 *  - Clever's HC (clever_lz4_compress_hc_ws) gives LZ4_compress_HC_extStateHC's bytes at
 *    levels 3 to 12;
 *  - every such block, and lz4_flex's (both modes), decodes through Clever into an
 *    exact-size buffer and into a large one, through liblz4, and through lz4_flex; one
 *    byte short of its size fails in Clever as in liblz4;
 *  - the allocating entries give the workspace entries' bytes.
 * Expected bytes come from liblz4 and the input, never from the code under test. Exit 1
 * on any difference.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <lz4.h>
#include <lz4hc.h>
#include "clever_lz4.h"
#include "lz4flex.h"

static int bad = 0, quiet = 0;
static long checks = 0;
static uint8_t *ws, *wshc;
static void *state, *statehc;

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

/* block z (zn bytes) of input src (n bytes): every decoder gives src */
static void decode_all(const char *name, const char *what, const uint8_t *z, size_t zn, const uint8_t *src, size_t n) {
  uint8_t *d = malloc(n + 64), *big = malloc(2 * n + 4096);
  checks++;
  uint64_t r = clever_lz4_decompress_safe(z, zn, d, n);
  if (r != n || memcmp(d, src, n)) FAIL("%s %s: clever exact r=%llu", name, what, (unsigned long long)r);
  r = clever_lz4_decompress_safe(z, zn, big, 2 * n + 4096);
  if (r != n || memcmp(big, src, n)) FAIL("%s %s: clever large r=%llu", name, what, (unsigned long long)r);
  int l = LZ4_decompress_safe((const char *)z, (char *)d, (int)zn, (int)n);
  if (l != (int)n || memcmp(d, src, n)) FAIL("%s %s: liblz4 l=%d", name, what, l);
  int64_t f = lz4flex_decompress(z, zn, d, n);
  if (f != (int64_t)n || memcmp(d, src, n)) FAIL("%s %s: lz4_flex f=%lld", name, what, (long long)f);
  if (n > 0) {
    uint64_t s = clever_lz4_decompress_safe(z, zn, d, n - 1);
    int ls = LZ4_decompress_safe((const char *)z, (char *)d, (int)zn, (int)n - 1);
    if (!clever_lz4_is_error(s) || ls >= 0) FAIL("%s %s: one byte short: clever %llu liblz4 %d", name, what, (unsigned long long)s, ls);
  }
  free(d);
  free(big);
}

static void check_input(const char *name, const uint8_t *src, size_t n) {
  int bound = LZ4_compressBound((int)n);
  uint8_t *a = malloc((size_t)bound + 64), *b = malloc((size_t)bound + 64);
  static const int accels[] = {1, 2, 7, 17, 65537};
  for (int k = 0; k < 5; k++) {
    int acc = accels[k];
    int za = LZ4_compress_fast_extState(state, (const char *)src, (char *)a, (int)n, bound, acc);
    uint64_t zb = clever_lz4_compress_fast_ws(src, n, b, (uint64_t)bound, (uint64_t)acc, ws, clever_lz4_ws_size_fast());
    checks++;
    if (za <= 0 || zb != (uint64_t)za || memcmp(a, b, (size_t)za)) { FAIL("%s fast accel %d: liblz4 %d clever %llu", name, acc, za, (unsigned long long)zb); continue; }
    /* at exactly the block's size and one byte short (scratch buffers: a stays the block) */
    uint8_t *ta = malloc((size_t)bound + 64), *tb = malloc((size_t)bound + 64);
    for (int d = 0; d <= 1; d++) {
      int cap = za - d;
      int ya = LZ4_compress_fast_extState(state, (const char *)src, (char *)ta, (int)n, cap, acc);
      uint64_t yb = clever_lz4_compress_fast_ws(src, n, tb, (uint64_t)cap, (uint64_t)acc, ws, clever_lz4_ws_size_fast());
      int ok = !clever_lz4_is_error(yb);
      if ((ya > 0) != ok || (ok && (yb != (uint64_t)ya || memcmp(ta, tb, (size_t)ya))))
        FAIL("%s fast accel %d cap %d: liblz4 %d clever %llu", name, acc, cap, ya, (unsigned long long)yb);
    }
    free(ta);
    free(tb);
    if (k == 0) {
      uint64_t zc = clever_lz4_compress_fast(src, n, b, (uint64_t)bound, 1);
      if (zc != (uint64_t)za || memcmp(a, b, (size_t)za)) FAIL("%s allocating fast differs", name);
    }
    decode_all(name, "fast", a, (size_t)za, src, n);
  }
  for (int lvl = 3; lvl <= 12; lvl++) {
    if (n > (1 << 20) && lvl > 10) continue;   /* the slowest levels on the small inputs only */
    int za = LZ4_compress_HC_extStateHC(statehc, (const char *)src, (char *)a, (int)n, bound, lvl);
    uint64_t zb = clever_lz4_compress_hc_ws(src, n, b, (uint64_t)bound, lvl, wshc, clever_lz4_ws_size_hc());
    checks++;
    if (za <= 0 || zb != (uint64_t)za || memcmp(a, b, (size_t)za)) { FAIL("%s HC %d: liblz4 %d clever %llu", name, lvl, za, (unsigned long long)zb); continue; }
    if (lvl == 9) {
      uint8_t *ta = malloc((size_t)bound + 64), *tb = malloc((size_t)bound + 64);
      uint64_t zc = clever_lz4_compress_hc(src, n, tb, (uint64_t)bound, 9);
      if (zc != (uint64_t)za || memcmp(a, tb, (size_t)za)) FAIL("%s allocating HC differs", name);
      int ya = LZ4_compress_HC_extStateHC(statehc, (const char *)src, (char *)ta, (int)n, za - 1, lvl);
      uint64_t yb = clever_lz4_compress_hc_ws(src, n, tb, (uint64_t)za - 1, lvl, wshc, clever_lz4_ws_size_hc());
      if ((ya > 0) != !clever_lz4_is_error(yb)) FAIL("%s HC one byte short: liblz4 %d clever %llu", name, ya, (unsigned long long)yb);
      free(ta);
      free(tb);
    }
    decode_all(name, "hc", a, (size_t)za, src, n);
  }
  /* lz4_flex asks for more room than LZ4_compressBound on small inputs */
  uint8_t *c = malloc((size_t)bound * 2 + 64);
  int64_t f = lz4flex_compress(src, n, c, (size_t)bound * 2 + 64);
  if (f < 0) FAIL("%s lz4_flex compress failed", name); else decode_all(name, "lz4_flex", c, (size_t)f, src, n);
  f = lz4flexu_compress(src, n, c, (size_t)bound * 2 + 64);
  if (f < 0) FAIL("%s lz4_flex (unsafe) compress failed", name); else decode_all(name, "lz4_flex-unsafe", c, (size_t)f, src, n);
  free(c);
  free(a);
  free(b);
}

int main(int argc, char **argv) {
  int i = 1;
  if (i < argc && !strcmp(argv[i], "-q")) { quiet = 1; i++; }
  ws = malloc(clever_lz4_ws_size_fast());
  wshc = malloc(clever_lz4_ws_size_hc());
  state = malloc((size_t)LZ4_sizeofState());
  statehc = malloc((size_t)LZ4_sizeofStateHC());
  int files = 0;
  for (; i < argc; i++) {
    size_t n;
    uint8_t *src = slurp(argv[i], &n);
    if (!src) { printf("cannot read %s\n", argv[i]); return 2; }
    const char *name = strrchr(argv[i], '/') ? strrchr(argv[i], '/') + 1 : argv[i];
    check_input(name, src, n);
    files++;
    free(src);
  }
  printf("bcheck: %d inputs, %ld block checks, %d failures\n", files, checks, bad);
  return bad != 0;
}
