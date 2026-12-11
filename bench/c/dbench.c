// Native decode speed: Clever's C against libbrotlidec on streams libbrotlienc makes of
// each file at qualities 5 and 11 (window 22). Median of 9 rounds of >= 100 ms each.
//   dbench FILE...
#include <brotli/encode.h>
#include <brotli/decode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "clever_brotli.h"
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
static int cmpd(const void *a, const void *b) { double x = *(double *)a, y = *(double *)b; return x < y ? -1 : x > y; }
static unsigned char *slurp(const char *p, size_t *n) {
  FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(2); }
  fseek(f, 0, SEEK_END); long m = ftell(f); fseek(f, 0, SEEK_SET);
  unsigned char *b = malloc(m + 1); if (m && fread(b, 1, m, f) != (size_t)m) exit(2); fclose(f); *n = m; return b;
}
int main(int argc, char **argv) {
  uint64_t wsn = clever_brotli_decode_ws_size(); uint8_t *ws = malloc(wsn);
  for (int a = 1; a < argc; a++) {
    size_t n; unsigned char *src = slurp(argv[a], &n);
    size_t cap = BrotliEncoderMaxCompressedSize(n) + 1024; unsigned char *enc = malloc(cap), *out = malloc(n + 64);
    int qs[] = {1, 5, 11};
    for (int qi = 0; qi < 3; qi++) {
      size_t en = cap; BrotliEncoderCompress(qs[qi], 22, BROTLI_MODE_GENERIC, n, src, &en, enc);
      double tc[9], tr[9];
      for (int r = 0; r < 9; r++) {
        for (int w = 0; w < 2; w++) {
          int it = 0; double t0 = now(), t1;
          do {
            if (w == 0) { uint64_t x = clever_brotli_decode(out, n, enc, en, ws, wsn); if (x != n) { printf("clever error\n"); return 1; } }
            else { size_t on = n; if (BrotliDecoderDecompress(en, enc, &on, out) != BROTLI_DECODER_RESULT_SUCCESS) return 1; }
            it++; t1 = now();
          } while (t1 - t0 < 0.1);
          (w ? tr : tc)[r] = (t1 - t0) / it;
        }
      }
      qsort(tc, 9, sizeof(double), cmpd); qsort(tr, 9, sizeof(double), cmpd);
      printf("%-40s q%-2d %8.1f MB/s clever  %8.1f MB/s libbrotlidec  ratio %.2f\n", argv[a], qs[qi], n / tc[4] / 1e6, n / tr[4] / 1e6, tr[4] / tc[4]);
    }
  }
  return 0;
}
