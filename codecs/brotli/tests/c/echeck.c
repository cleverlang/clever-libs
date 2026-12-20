// The encoder against the reference: every input encoded by Clever at qualities 0..4 and a
// set of windows, decoded by libbrotlidec (and by Clever) to the input, within
// clever_brotli_encode_bound; the size next to libbrotlienc's at the same quality. One
// byte less of destination than the stream needs fails with ERR_DST_TOO_SMALL, and the
// stream does not depend on what the workspace held.
//   echeck [-v] FILE...
#include <brotli/encode.h>
#include <brotli/decode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "clever_brotli.h"

static unsigned char *slurp(const char *p, size_t *n) {
  FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(2); }
  fseek(f, 0, SEEK_END); long m = ftell(f); fseek(f, 0, SEEK_SET);
  unsigned char *b = malloc(m + 1); if (m && fread(b, 1, m, f) != (size_t)m) exit(2); fclose(f); *n = m; return b;
}

// Reusing a larger workspace must not clear the bytes past this quality's table.
static int check_workspace(void) {
  uint8_t src[256] = {0};
  uint64_t cap = clever_brotli_encode_bound(sizeof src);
  uint64_t size = clever_brotli_encode_ws_size(4) + 64;
  uint8_t *enc = malloc(cap), *ws = malloc(size);
  for (int q = 0; q <= 4; q++) {
    uint64_t need = clever_brotli_encode_ws_size(q);
    uint64_t r = clever_brotli_encode(enc, cap, src, sizeof src, q, 22, ws, need - 1);
    if (!clever_brotli_is_error(r) || clever_brotli_error_code(r) != 2) {
      printf("FAIL q%d: expected ERR_WS_TOO_SMALL\n", q);
      return 1;
    }
    memset(ws, 0xA5, size);
    r = clever_brotli_encode(enc, cap, src, sizeof src, q, 22, ws, size);
    if (clever_brotli_is_error(r)) { printf("FAIL q%d: oversized workspace\n", q); return 1; }
    for (uint64_t i = need; i < size; i++) {
      if (ws[i] != 0xA5) { printf("FAIL q%d: workspace changed past its required size\n", q); return 1; }
    }
  }
  free(ws); free(enc);
  return 0;
}

int main(int argc, char **argv) {
  if (check_workspace()) return 1;
  int a = 1, verbose = 0;
  if (a < argc && !strcmp(argv[a], "-v")) { verbose = 1; a++; }
  long streams = 0, fails = 0; double ours[5] = {0}, refs[5] = {0};
  uint64_t dwn = clever_brotli_decode_ws_size(); uint8_t *dws = malloc(dwn);
  int wins[] = {10, 16, 22, 24};
  for (; a < argc; a++) {
    size_t n; unsigned char *src = slurp(argv[a], &n);
    uint64_t cap = clever_brotli_encode_bound(n);
    unsigned char *enc = malloc(cap + 16), *out = malloc(n + 16), *renc = malloc(BrotliEncoderMaxCompressedSize(n) + 1024);
    for (int q = 0; q <= 4; q++) {
      uint64_t wsn = clever_brotli_encode_ws_size(q); uint8_t *ws = malloc(wsn);
      for (int wi = 0; wi < 4; wi++) {
        int lg = wins[wi];
        uint64_t r = clever_brotli_encode(enc, cap, src, n, q, lg, ws, wsn);
        streams++;
        if (clever_brotli_is_error(r)) { printf("FAIL %s q%d w%d: encode error %llu\n", argv[a], q, lg, (unsigned long long)clever_brotli_error_code(r)); fails++; continue; }
        size_t on = n + 16;
        BrotliDecoderResult dr = BrotliDecoderDecompress(r, enc, &on, out);
        if (dr != BROTLI_DECODER_RESULT_SUCCESS || on != n || memcmp(out, src, n)) {
          printf("FAIL %s q%d w%d: libbrotlidec %s (%zu bytes)\n", argv[a], q, lg, dr == BROTLI_DECODER_RESULT_SUCCESS ? "decodes something else" : "rejects it", on); fails++;
          char p[512]; snprintf(p, sizeof p, "out/echeck-fail-q%d-w%d.br", q, lg); FILE *f = fopen(p, "wb"); fwrite(enc, 1, r, f); fclose(f);
          continue;
        }
        uint64_t c = clever_brotli_decode(out, n, enc, r, dws, dwn);
        if (clever_brotli_is_error(c) || c != n || memcmp(out, src, n)) { printf("FAIL %s q%d w%d: Clever's decoder disagrees\n", argv[a], q, lg); fails++; continue; }
        if (r > 0) {
          uint64_t r2 = clever_brotli_encode(enc, r - 1, src, n, q, lg, ws, wsn);
          if (!clever_brotli_is_error(r2) || clever_brotli_error_code(r2) != 1) { printf("FAIL %s q%d w%d: one byte short gives %llu\n", argv[a], q, lg, (unsigned long long)r2); fails++; }
        }
        if (wi == 2) {
          // the same stream whatever the workspace held
          unsigned char *e2 = malloc(r + 16);
          memset(ws, 0x5A ^ q, wsn);
          uint64_t r3 = clever_brotli_encode(e2, r, src, n, q, lg, ws, wsn);
          if (r3 != r || memcmp(e2, enc, r)) { printf("FAIL %s q%d w%d: the stream depends on the workspace's contents\n", argv[a], q, lg); fails++; }
          free(e2);
          size_t rn = BrotliEncoderMaxCompressedSize(n) + 1024;
          BrotliEncoderCompress(q, lg, BROTLI_MODE_GENERIC, n, src, &rn, renc);
          ours[q] += r; refs[q] += rn;
          if (verbose) printf("  %s q%d: %llu vs libbrotlienc %zu (%.3f)\n", argv[a], q, (unsigned long long)r, rn, (double)r / rn);
        }
      }
      free(ws);
    }
    free(src); free(enc); free(out); free(renc);
  }
  printf("encode: %ld streams decoded by libbrotlidec and Clever to their input, %ld failures; size vs libbrotlienc (window 22):", streams, fails);
  for (int q = 0; q <= 4; q++) printf(" q%d %.3f", q, refs[q] ? ours[q] / refs[q] : 0);
  printf("\n");
  return fails != 0;
}
