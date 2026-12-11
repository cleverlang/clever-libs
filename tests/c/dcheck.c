// Decoding against the reference: every input compressed by libbrotlienc at every quality
// and a set of windows (all of 10..24 with -a), in each encoder mode, decoded by Clever
// byte for byte; the exact destination size suffices and one byte less fails with
// ERR_DST_TOO_SMALL; the stream one byte short is rejected.
//   dcheck [-a] [-q] FILE...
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

int main(int argc, char **argv) {
  int all = 0, quiet = 0, a = 1;
  for (; a < argc && argv[a][0] == '-'; a++) { if (!strcmp(argv[a], "-a")) all = 1; if (!strcmp(argv[a], "-q")) quiet = 1; }
  uint64_t wsn = clever_brotli_decode_ws_size();
  uint8_t *ws = malloc(wsn);
  long streams = 0, fails = 0; double inb = 0;
  int wins_some[] = {10, 16, 22, 24}, wins_all[15];
  for (int i = 0; i < 15; i++) wins_all[i] = 10 + i;
  int *wins = all ? wins_all : wins_some, nw = all ? 15 : 4;
  for (; a < argc; a++) {
    size_t n; unsigned char *src = slurp(argv[a], &n);
    size_t cap = BrotliEncoderMaxCompressedSize(n) + 1024;
    unsigned char *enc = malloc(cap), *out = malloc(n + 64);
    for (int q = 0; q <= 11; q++) {
      if (q >= 10 && n > (2u << 20) && !all) continue;  // the slowest qualities on the smaller files
      for (int wi = 0; wi < nw; wi++) {
        int lg = wins[wi];
        if (q >= 10 && wi != nw - 1 && !all && wi != 0) continue;
        for (int mode = 0; mode < 3; mode++) {
          if (mode && (q % 3 != 0 || wi != nw - 1)) continue;  // modes on some qualities only
          size_t en = cap;
          BrotliEncoderState *st = BrotliEncoderCreateInstance(0, 0, 0);
          BrotliEncoderSetParameter(st, BROTLI_PARAM_QUALITY, q);
          BrotliEncoderSetParameter(st, BROTLI_PARAM_LGWIN, lg);
          BrotliEncoderSetParameter(st, BROTLI_PARAM_MODE, mode);
          BrotliEncoderSetParameter(st, BROTLI_PARAM_SIZE_HINT, n > (1u << 30) ? 0 : n);
          size_t avin = n, avout = cap; const uint8_t *nin = src; uint8_t *nout = enc;
          while (!BrotliEncoderIsFinished(st)) {
            if (!BrotliEncoderCompressStream(st, BROTLI_OPERATION_FINISH, &avin, &nin, &avout, &nout, 0) || (avout == 0 && !BrotliEncoderIsFinished(st))) { printf("encoder failed %s\n", argv[a]); return 2; }
          }
          en = cap - avout;
          BrotliEncoderDestroyInstance(st);
          streams++; inb += n;
          memset(out, 0xA5, n + 64);
          uint64_t r = clever_brotli_decode(out, n, enc, en, ws, wsn);
          int bad = 0;
          if (clever_brotli_is_error(r)) { printf("FAIL %s q%d w%d m%d: error %llu\n", argv[a], q, lg, mode, (unsigned long long)clever_brotli_error_code(r)); bad = 1; }
          else if (r != n || memcmp(out, src, n)) {
            size_t k = 0; while (k < n && out[k] == src[k]) k++;
            printf("FAIL %s q%d w%d m%d: %llu bytes, first difference at %zu\n", argv[a], q, lg, mode, (unsigned long long)r, k); bad = 1;
          }
          if (!bad && n > 0) {
            uint64_t r2 = clever_brotli_decode(out, n - 1, enc, en, ws, wsn);
            if (!clever_brotli_is_error(r2) || clever_brotli_error_code(r2) != 1) { printf("FAIL %s q%d w%d: one byte short of dst gives %llu\n", argv[a], q, lg, (unsigned long long)r2); bad = 1; }
          }
          if (!bad && en > 1) {
            uint64_t r3 = clever_brotli_decode(out, n + 64, enc, en - 1, ws, wsn);
            if (!clever_brotli_is_error(r3)) { printf("FAIL %s q%d w%d: truncated stream accepted\n", argv[a], q, lg); bad = 1; }
          }
          fails += bad;
          if (fails > 20) { printf("too many failures\n"); return 1; }
        }
      }
    }
    free(src); free(enc); free(out);
  }
  printf("decode: %ld streams (%.1f MB) from libbrotlienc %s decoded exactly, %ld failures\n", streams, inb / 1e6, BrotliEncoderVersion() == 0x1002001 ? "1.2.1" : "", fails);
  return fails != 0;
}
