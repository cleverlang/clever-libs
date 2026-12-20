/* Boundary cases of the C ABI, each against libzstd's verdict where libzstd has the same
 * entry: empty and NULL buffers, capacities 0 and exactly the bound, workspaces one byte
 * too small and empty, truncated headers, the content-size query, and levels out of range.
 * Buffers are malloc'd at their exact size, so ASan sees any access past them. Prints one
 * line per failure and a summary; exit 1 on any failure.
 *
 *   edges
 */
#define ZSTD_STATIC_LINKING_ONLY
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zstd.h>
#include "zstd_clever.h"

static int bad = 0, checks = 0;

static void expect(int ok, const char *what) {
  checks++;
  if (!ok) { printf("FAIL %s\n", what); bad++; }
}

static uint8_t *dup(const void *p, size_t n) {
  uint8_t *b = malloc(n ? n : 1);
  if (n) memcpy(b, p, n);
  return b;
}

/* both fail, or both succeed with the same size */
static void same(uint64_t c, size_t r, const char *what) {
  int ok = clever_zstd_is_error(c) ? ZSTD_isError(r) : (!ZSTD_isError(r) && c == r);
  if (!ok) printf("  clever %s, libzstd %s\n", clever_zstd_is_error(c) ? ZSTD_getErrorName((size_t)c) : "ok",
                  ZSTD_isError(r) ? ZSTD_getErrorName(r) : "ok");
  expect(ok, what);
}

int main(void) {
  uint64_t dsz = clever_zstd_dctx_size();
  uint8_t *dws = malloc(dsz);
  uint8_t text[4096];
  for (size_t i = 0; i < sizeof text; i++) text[i] = (uint8_t)"the quick brown fox "[i % 20] + (uint8_t)(i / 997);

  /* ---- decompression */
  same(clever_zstd_decompress_ws(NULL, 0, NULL, 0, dws, dsz), ZSTD_decompress(NULL, 0, NULL, 0), "decompress: empty source");
  same(clever_zstd_decompress(NULL, 0, NULL, 0), ZSTD_decompress(NULL, 0, NULL, 0), "decompress (alloc): empty source");
  size_t zb = ZSTD_compressBound(sizeof text);
  uint8_t *z = malloc(zb);
  size_t zn = ZSTD_compress(z, zb, text, sizeof text, 3);
  for (size_t cut = 0; cut < zn; cut++) {  /* every prefix of a valid frame */
    uint8_t *p = dup(z, cut), *out = malloc(sizeof text);
    uint64_t c = clever_zstd_decompress_ws(out, sizeof text, p, cut, dws, dsz);
    size_t r = ZSTD_decompress(out, sizeof text, p, cut);
    char what[64];
    snprintf(what, sizeof what, "decompress: frame truncated to %zu bytes", cut);
    same(c, r, what);
    free(p); free(out);
  }
  {
    uint8_t *p = dup(z, zn);
    same(clever_zstd_decompress_ws(NULL, 0, p, zn, dws, dsz), ZSTD_decompress(NULL, 0, p, zn), "decompress: capacity 0");
    uint8_t *out = malloc(sizeof text);
    uint64_t c = clever_zstd_decompress_ws(out, sizeof text, p, zn, dws, dsz - 1);
    expect(clever_zstd_is_error(c) && clever_zstd_error_code(c) == ZSTD_error_workSpace_tooSmall, "decompress: workspace one byte short");
    c = clever_zstd_decompress_ws(out, sizeof text, p, zn, NULL, 0);
    expect(clever_zstd_is_error(c) && clever_zstd_error_code(c) == ZSTD_error_workSpace_tooSmall, "decompress: no workspace");
    c = clever_zstd_decompress_ws(out, sizeof text, p, zn, dws, dsz);
    expect(c == sizeof text && memcmp(out, text, sizeof text) == 0, "decompress: the frame itself");
    free(out); free(p);
  }
  /* an empty frame decodes into no room at all */
  {
    uint8_t e[32];
    size_t en = ZSTD_compress(e, sizeof e, NULL, 0, 1);
    uint8_t *p = dup(e, en);
    same(clever_zstd_decompress_ws(NULL, 0, p, en, dws, dsz), ZSTD_decompress(NULL, 0, p, en), "decompress: empty frame, capacity 0");
    free(p);
  }

  /* ---- the content-size query */
  for (size_t cut = 0; cut <= 18 && cut <= zn; cut++) {
    uint8_t *p = dup(z, cut);
    unsigned long long r = ZSTD_getFrameContentSize(p, cut);
    uint64_t c = clever_zstd_get_frame_content_size(p, cut);
    char what[64];
    snprintf(what, sizeof what, "content size: header truncated to %zu bytes", cut);
    /* a header too short to read is an error for Clever; libzstd says so too (ERROR) or that it needs more */
    int ok = c == r || (c == ZSTD_CONTENTSIZE_ERROR && r == ZSTD_CONTENTSIZE_ERROR) ||
             (c == ZSTD_CONTENTSIZE_ERROR && cut < ZSTD_frameHeaderSize(z, zn));
    if (!ok) printf("  clever %llu, libzstd %llu\n", (unsigned long long)c, r);
    expect(ok, what);
    free(p);
  }

  /* ---- compression */
  for (int lv = 1; lv <= 19; lv += 6) {
    size_t n = sizeof text;
    uint64_t bound = clever_zstd_compress_bound(n);
    uint64_t csz = clever_zstd_cctx_size(lv, n);
    uint8_t *cws = malloc(csz), *dst = malloc(bound), *back = malloc(n);
    uint64_t c = clever_zstd_compress_ws(dst, bound, text, n, lv, 1, cws, csz);
    expect(!clever_zstd_is_error(c) && c <= bound, "compress: into exactly the bound");
    size_t d = ZSTD_decompress(back, n, dst, (size_t)c);
    expect(d == n && memcmp(back, text, n) == 0, "compress: the frame decodes");
    c = clever_zstd_compress_ws(NULL, 0, text, n, lv, 0, cws, csz);
    expect(clever_zstd_is_error(c) && clever_zstd_error_code(c) == ZSTD_error_dstSize_tooSmall, "compress: capacity 0");
    c = clever_zstd_compress_ws(dst, bound, text, n, lv, 0, cws, csz - 1);
    expect(clever_zstd_is_error(c) && clever_zstd_error_code(c) == ZSTD_error_workSpace_tooSmall, "compress: workspace one byte short");
    c = clever_zstd_compress_ws(dst, bound, text, n, lv, 0, NULL, 0);
    expect(clever_zstd_is_error(c) && clever_zstd_error_code(c) == ZSTD_error_workSpace_tooSmall, "compress: no workspace");
    free(cws); free(dst); free(back);
  }
  /* the empty input, NULL, at the bound of 0 bytes */
  {
    uint64_t bound = clever_zstd_compress_bound(0);
    uint64_t csz = clever_zstd_cctx_size(3, 0);
    uint8_t *cws = malloc(csz), *dst = malloc(bound);
    uint64_t c = clever_zstd_compress_ws(dst, bound, NULL, 0, 3, 1, cws, csz);
    expect(!clever_zstd_is_error(c), "compress: empty input");
    if (!clever_zstd_is_error(c)) {
      uint8_t *p = dup(dst, (size_t)c);
      expect(ZSTD_decompress(NULL, 0, p, (size_t)c) == 0, "compress: the empty frame decodes to nothing");
      expect(ZSTD_getFrameContentSize(p, (size_t)c) == 0, "compress: the empty frame records size 0");
      free(p);
    }
    c = clever_zstd_compress(dst, bound, NULL, 0, 3);
    expect(!clever_zstd_is_error(c), "compress (alloc): empty input");
    free(cws); free(dst);
  }
  /* levels out of range clamp, as documented */
  {
    int odd[] = {INT_MIN, -100, -1, 0, 20, 22, 1000, INT_MAX};
    for (size_t i = 0; i < sizeof odd / sizeof odd[0]; i++) {
      size_t n = sizeof text;
      uint64_t bound = clever_zstd_compress_bound(n);
      uint8_t *dst = malloc(bound), *back = malloc(n);
      uint64_t c = clever_zstd_compress(dst, bound, text, n, odd[i]);
      char what[64];
      snprintf(what, sizeof what, "compress: level %d", odd[i]);
      expect(!clever_zstd_is_error(c) && ZSTD_decompress(back, n, dst, (size_t)c) == n && memcmp(back, text, n) == 0, what);
      free(dst); free(back);
    }
  }
  /* the bound is libzstd's ZSTD_compressBound, so buffers sized for libzstd fit */
  {
    size_t sizes[] = {0, 1, 255, 256, 65535, 65536, 131071, 131072, 131073, 1u << 20, (size_t)1 << 32};
    for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
      char what[64];
      snprintf(what, sizeof what, "compress bound of %zu", sizes[i]);
      expect(clever_zstd_compress_bound(sizes[i]) == ZSTD_compressBound(sizes[i]), what);
    }
  }

  printf("edges: %d checks, %d failures\n", checks, bad);
  free(z); free(dws);
  return bad != 0;
}
