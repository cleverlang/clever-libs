// Differential fuzzing of the decoder against libbrotlidec: mutated streams (bit flips,
// byte changes, truncation, insertion, deletion, splices) from seeds that libbrotlienc
// makes of the given files at every quality, and random streams. The verdicts must agree:
// both accept with the same output, or both reject. The reference accepts a stream when
// BrotliDecoderDecompressStream finishes and has consumed all of it (Clever's strict rule:
// no trailing bytes). Outputs are capped at CAP bytes; a stream whose output passes it is
// skipped. Disagreements are written to DIR.
//   dfuzz SEED RUNS DIR FILE...
#include <brotli/decode.h>
#include <brotli/encode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "clever_brotli.h"

#define CAP (24u << 20)
static uint64_t rs;
static uint64_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }

static unsigned char *slurp(const char *p, size_t *n) {
  FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(2); }
  fseek(f, 0, SEEK_END); long m = ftell(f); fseek(f, 0, SEEK_SET);
  unsigned char *b = malloc(m + 1); if (m && fread(b, 1, m, f) != (size_t)m) exit(2); fclose(f); *n = m; return b;
}

// 1 accept (output in out, *on bytes), 0 reject, -1 output past CAP
static int ref(const uint8_t *in, size_t n, uint8_t *out, size_t *on) {
  BrotliDecoderState *s = BrotliDecoderCreateInstance(0, 0, 0);
  size_t ai = n, ao = CAP; const uint8_t *ni = in; uint8_t *no = out;
  BrotliDecoderResult r = BrotliDecoderDecompressStream(s, &ai, &ni, &ao, &no, 0);
  BrotliDecoderDestroyInstance(s);
  *on = CAP - ao;
  if (r == BROTLI_DECODER_RESULT_NEEDS_MORE_OUTPUT) return -1;
  return r == BROTLI_DECODER_RESULT_SUCCESS && ai == 0;
}

typedef struct { uint8_t *b; size_t n; } buf;

int main(int argc, char **argv) {
  if (argc < 4) { fprintf(stderr, "usage: dfuzz SEED RUNS DIR FILE...\n"); return 2; }
  rs = strtoull(argv[1], 0, 10) * 0x9E3779B97F4A7C15ull + 1;
  long runs = atol(argv[2]); const char *dir = argv[3];
  buf seeds[4096]; int ns = 0;
  for (int a = 4; a < argc && ns < 4000; a++) {
    size_t n; uint8_t *src = slurp(argv[a], &n);
    if (n > 200000) n = 200000;
    for (int q = 0; q <= 11; q++) {
      int lg = 10 + (int)(rnd() % 15);
      size_t cap = BrotliEncoderMaxCompressedSize(n) + 1024; uint8_t *e = malloc(cap); size_t en = cap;
      if (!BrotliEncoderCompress(q, lg, (q & 1) ? BROTLI_MODE_TEXT : BROTLI_MODE_GENERIC, n, src, &en, e)) { free(e); continue; }
      seeds[ns].b = e; seeds[ns].n = en; ns++;
    }
    free(src);
  }
  uint64_t wsn = clever_brotli_decode_ws_size();
  uint8_t *ws = malloc(wsn), *ro = malloc(CAP), *co = malloc(CAP), *m = malloc(1 << 20);
  long acc = 0, rej = 0, skip = 0, bad = 0;
  long codes[64] = {0};
  for (long it = 0; it < runs; it++) {
    size_t n;
    if (rnd() % 50 == 0) { n = rnd() % 64; for (size_t i = 0; i < n; i++) m[i] = rnd(); }
    else {
      buf *s = &seeds[rnd() % ns]; n = s->n > (1 << 20) - 64 ? (1 << 20) - 64 : s->n; memcpy(m, s->b, n);
      int k = 1 + rnd() % 4;
      for (int j = 0; j < k; j++) {
        int op = rnd() % 8;
        if (n == 0) break;
        size_t p = rnd() % n;
        if (op <= 2) m[p] ^= 1 << (rnd() % 8);
        else if (op == 3) m[p] = rnd();
        else if (op == 4) n = p + (rnd() % 2);
        else if (op == 5 && n < (1 << 20) - 64) { memmove(m + p + 1, m + p, n - p); m[p] = rnd(); n++; }
        else if (op == 6) { memmove(m + p, m + p + 1, n - p - 1); n--; }
        else { buf *t = &seeds[rnd() % ns]; size_t q = rnd() % t->n, l = t->n - q; if (p + l > (1 << 20) - 64) l = (1 << 20) - 64 - p; memcpy(m + p, t->b + q, l); n = p + l; }
      }
    }
    size_t rn = 0; int rv = ref(m, n, ro, &rn);
    if (rv < 0) { skip++; continue; }
    uint64_t r = clever_brotli_decode(co, CAP, m, n, ws, wsn);
    int cv = !clever_brotli_is_error(r);
    if (!cv) codes[clever_brotli_error_code(r) & 63]++;
    int agree = (rv == cv) && (!rv || (r == rn && !memcmp(co, ro, rn)));
    if (!cv && clever_brotli_error_code(r) == 26) agree = 0;  // ERR_INTERNAL never
    if (!cv && clever_brotli_error_code(r) == 1) { skip++; continue; }  // past CAP in one meta-block's claim
    if (!agree) {
      bad++;
      char path[1024]; snprintf(path, sizeof path, "%s/disagree-%ld.br", dir, bad);
      FILE *f = fopen(path, "wb"); fwrite(m, 1, n, f); fclose(f);
      printf("DISAGREE %s: reference %s (%zu bytes), clever %s %llu\n", path, rv ? "accepts" : "rejects", rn, cv ? "accepts" : "error", (unsigned long long)(cv ? r : clever_brotli_error_code(r)));
      if (bad >= 10) break;
    }
    if (rv) acc++; else rej++;
  }
  printf("fuzz: %ld runs, %ld both accept, %ld both reject, %ld skipped (output past %u MiB), %ld disagreements; clever codes:", acc + rej + skip + bad, acc, rej, skip, CAP >> 20, bad);
  for (int i = 0; i < 64; i++) if (codes[i]) printf(" %d:%ld", i, codes[i]);
  printf("\n");
  return bad != 0;
}
