// Encoder fuzzing against the reference: random inputs built to exercise every prefix-code
// shape (tiny alphabets with skewed frequencies, so 1..4-symbol simple codes with lengths
// 1,1 / 1,2,2 / 2,2,2,2 / 1,2,3,3 appear for literals, commands and distances), plus
// repeats, runs and random slices of the seed files. Each input is encoded by Clever at
// every quality 0..4 and a window from 10..24, and the stream must decode with libbrotlidec
// and with Clever's decoder to the input.
//   efuzz SEED RUNS [FILE...]
#include <brotli/decode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "clever_brotli.h"

static uint64_t st;
static uint64_t rnd(void) { st ^= st << 13; st ^= st >> 7; st ^= st << 17; return st; }
static unsigned char *slurp(const char *p, size_t *n) {
  FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(2); }
  fseek(f, 0, SEEK_END); long m = ftell(f); fseek(f, 0, SEEK_SET);
  unsigned char *b = malloc(m + 1); if (m && fread(b, 1, m, f) != (size_t)m) exit(2); fclose(f); *n = m; return b;
}

int main(int argc, char **argv) {
  if (argc < 3) { fprintf(stderr, "efuzz SEED RUNS [FILE...]\n"); return 2; }
  st = strtoull(argv[1], 0, 10) * 2654435761u + 1; long runs = atol(argv[2]);
  int nseeds = argc - 3; unsigned char **seeds = calloc(nseeds + 1, sizeof *seeds); size_t *sn = calloc(nseeds + 1, sizeof *sn);
  for (int i = 0; i < nseeds; i++) seeds[i] = slurp(argv[3 + i], &sn[i]);
  enum { MAXN = 1 << 16 };
  unsigned char *src = malloc(MAXN), *out = malloc(MAXN + 16);
  uint64_t cap = clever_brotli_encode_bound(MAXN); unsigned char *enc = malloc(cap);
  uint64_t dwn = clever_brotli_decode_ws_size(); uint8_t *dws = malloc(dwn);
  uint8_t *ews[5]; uint64_t ewn[5];
  for (int q = 0; q <= 4; q++) { ewn[q] = clever_brotli_encode_ws_size(q); ews[q] = malloc(ewn[q]); }
  long streams = 0, fails = 0;
  for (long r = 0; r < runs; r++) {
    size_t n; int kind = rnd() % 4;
    size_t lim = (rnd() % 8 == 0) ? MAXN : (rnd() % 4 == 0 ? 2000 : 48);
    n = rnd() % (lim + 1);
    if (kind <= 1 || nseeds == 0) {
      // a small alphabet with skewed frequencies
      int k = 1 + rnd() % (kind == 0 ? 5 : 20); unsigned char al[20]; unsigned w[20], tot = 0;
      for (int i = 0; i < k; i++) { al[i] = rnd(); w[i] = 1 + (rnd() % 4 == 0 ? rnd() % 200 : rnd() % 8); tot += w[i]; }
      for (size_t i = 0; i < n; i++) { unsigned x = rnd() % tot; int j = 0; while (x >= w[j]) x -= w[j++]; src[i] = al[j]; }
    } else if (kind == 2) {
      // runs and short repeats
      size_t i = 0;
      while (i < n) {
        size_t len = 1 + rnd() % 40; unsigned char c = rnd() % 4 + 'a';
        if (i > 0 && rnd() % 2) { size_t d = 1 + rnd() % i; for (size_t j = 0; j < len && i < n; j++, i++) src[i] = src[i - d]; }
        else for (size_t j = 0; j < len && i < n; j++) src[i++] = c;
      }
    } else {
      // a slice of a seed file, a few bytes changed
      int s = rnd() % nseeds; if (n > sn[s]) n = sn[s];
      size_t off = sn[s] > n ? rnd() % (sn[s] - n + 1) : 0; memcpy(src, seeds[s] + off, n);
      if (n) for (int m = rnd() % 4; m > 0; m--) src[rnd() % n] = rnd();
    }
    for (int q = 0; q <= 4; q++) {
      int lg = 10 + rnd() % 15;
      uint64_t e = clever_brotli_encode(enc, cap, src, n, q, lg, ews[q], ewn[q]);
      streams++;
      const char *why = 0;
      if (clever_brotli_is_error(e)) why = "encode error";
      else {
        size_t on = MAXN + 16;
        if (BrotliDecoderDecompress(e, enc, &on, out) != BROTLI_DECODER_RESULT_SUCCESS || on != n || memcmp(out, src, n)) why = "libbrotlidec disagrees";
        else {
          uint64_t c = clever_brotli_decode(out, n, enc, e, dws, dwn);
          if (clever_brotli_is_error(c) || c != n || memcmp(out, src, n)) why = "Clever's decoder disagrees";
        }
      }
      if (why) {
        fails++;
        char p[256]; snprintf(p, sizeof p, "out/efuzz-fail-%ld-q%d-w%d.bin", r, q, lg);
        FILE *f = fopen(p, "wb"); if (f) { fwrite(src, 1, n, f); fclose(f); }
        if (fails <= 10) printf("FAIL run %ld q%d w%d (%zu bytes, saved %s): %s\n", r, q, lg, n, p, why);
      }
    }
  }
  printf("efuzz: %ld streams from %ld random inputs decoded by libbrotlidec and Clever to their input, %ld failures\n", streams, runs, fails);
  return fails != 0;
}
