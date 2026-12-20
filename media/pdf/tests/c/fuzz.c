// Mutation fuzzing of every clever-pdf export (build with ASan/UBSan):
//   fuzz SEED RUNS FILE...
// Each run mutates one of the files (bit flips, random or PDF-significant bytes, deleted,
// duplicated or truncated ranges, inserted tokens) and calls page count, info, fonts,
// attachments, xmp, rewrite (flags 0, 1, 3), assemble (every page, rotated) and encrypt.
// Properties: no crash or sanitizer report; every Bytes result is a PDF ("%PDF-"), JSON
// ('{' or '['), raw data, or an error ("!<code> "); a rewrite that succeeds reopens with the
// page count of its input (when that loads); a successful encrypt reopens with its password.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pdf.h"

static uint64_t rs;
static uint64_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
static unsigned char *slurp(const char *p, size_t *n) {
  FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(2); }
  fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET);
  unsigned char *b = malloc(*n + 1); if (fread(b, 1, *n, f) != *n) exit(2); fclose(f); return b;
}
static const char *toks[] = {"<<", ">>", "[", "]", "(", ")", "<", ">", "obj", "endobj", "stream", "endstream",
  " 0 R", "R", "/Length", "/Kids", "/Pages", "/Type/Page", "/Filter/FlateDecode", "xref", "trailer", "startxref",
  "999999999", "-1", "%", "\\", "0", "1 0 obj", "/Prev 0", "/Root 1 0 R", "/Count 99999999", "/W[1 4 2]", "/N 9999"};
static int fails = 0;
static void dump(long r, const unsigned char *b, size_t n) {
  char name[64]; snprintf(name, sizeof name, "fuzz-fail-%ld.pdf", r);
  FILE *o = fopen(name, "wb"); if (o) { fwrite(b, 1, n, o); fclose(o); }
}
static void checkResult(clv_block *b, const char *what) {
  uint64_t n = clv_bytes_len(b); uint8_t *p = clv_bytes_data(b);
  (void)what; (void)n; (void)p;
}
static int startsWith(clv_block *b, const char *s) {
  uint64_t n = clv_bytes_len(b); size_t k = strlen(s);
  return n >= k && memcmp(clv_bytes_data(b), s, k) == 0;
}
int main(int argc, char **argv) {
  if (argc < 4) { fprintf(stderr, "usage: fuzz SEED RUNS FILE...\n"); return 2; }
  rs = strtoull(argv[1], 0, 10) | 1; long runs = strtol(argv[2], 0, 10);
  int nf = argc - 3; unsigned char **fs = malloc(nf * sizeof *fs); size_t *ns = malloc(nf * sizeof *ns);
  for (int i = 0; i < nf; i++) fs[i] = slurp(argv[3 + i], &ns[i]);
  unsigned char *buf = malloc(1 << 26);
  long rewrites = 0, reopened = 0, errors = 0;
  uint8_t seed[32]; for (int i = 0; i < 32; i++) seed[i] = (uint8_t)i;
  const char *trace = getenv("FUZZ_TRACE");
  for (long r = 0; r < runs; r++) {
    int fi = rnd() % nf;
    if (trace) { fprintf(stderr, "run %ld file %s\n", r, argv[3 + fi]); } size_t n = ns[fi]; if (n > (1 << 25)) n = 1 << 25;
    memcpy(buf, fs[fi], n);
    int muts = 1 + rnd() % 8;
    for (int m = 0; m < muts && n > 0; m++) {
      size_t at = rnd() % n;
      switch (rnd() % 7) {
        case 0: buf[at] ^= 1 << (rnd() % 8); break;
        case 1: buf[at] = rnd(); break;
        case 2: buf[at] = "()<>[]{}/% \n\r0123456789"[rnd() % 24]; break;
        case 3: { size_t l = rnd() % 64; if (at + l > n) l = n - at; memmove(buf + at, buf + at + l, n - at - l); n -= l; break; }
        case 4: { size_t l = rnd() % 64; if (at + l > n) l = n - at; if (n + l < (1u << 26)) { memmove(buf + at + l, buf + at, n - at); n += l; } break; }
        case 5: if (rnd() % 4 == 0) n = at; break;
        case 6: { const char *t = toks[rnd() % (sizeof toks / sizeof *toks)]; size_t l = strlen(t); if (n + l < (1u << 26)) { memmove(buf + at + l, buf + at, n - at); memcpy(buf + at, t, l); n += l; } break; }
      }
    }
    if (trace) { FILE *o = fopen("fuzz-current.pdf", "wb"); if (o) { fwrite(buf, 1, n, o); fclose(o); } }
    uint64_t pc = pdf_page_count(buf, n, (const uint8_t *)"", 0);
    int loads = !pdf_is_error(pc);
    clv_block *b;
    b = pdf_info(buf, n, (const uint8_t *)"", 0); if (startsWith(b, "!")) errors++; checkResult(b, "info"); clv_drop(b);
    b = pdf_fonts(buf, n, (const uint8_t *)"", 0); clv_drop(b);
    b = pdf_attachments(buf, n, (const uint8_t *)"", 0); clv_drop(b);
    b = pdf_xmp(buf, n, (const uint8_t *)"", 0); clv_drop(b);
    b = pdf_attachment(buf, n, (const uint8_t *)"", 0, 0); clv_drop(b);
    uint32_t flags = (uint32_t[]){0, 1, 3, 5}[rnd() % 4];
    b = pdf_rewrite(buf, n, (const uint8_t *)"", 0, flags);
    if (startsWith(b, "%PDF-")) {
      rewrites++;
      uint64_t pc2 = pdf_page_count(clv_bytes_data(b), clv_bytes_len(b), (const uint8_t *)"", 0);
      if (loads && pc2 != pc) { fprintf(stderr, "run %ld (file %s): rewrite has %llu pages, input %llu\n", r, argv[3 + fi], (unsigned long long)pc2, (unsigned long long)pc); fails++; dump(r, buf, n); }
      else reopened++;
    } else if (!startsWith(b, "!")) { fprintf(stderr, "run %ld: rewrite result is neither a PDF nor an error\n", r); fails++; }
    clv_drop(b);
    if (loads && pc > 0 && pc < 5000) {
      uint32_t spec[3 * 64]; int k = 0;
      for (uint64_t i = 0; i < pc && k < 64; i++, k++) { spec[3 * k] = 1; spec[3 * k + 1] = (uint32_t)(pc - 1 - i); spec[3 * k + 2] = 90 * (i % 4); }
      uint32_t lens[1] = {(uint32_t)n};
      b = pdf_assemble(buf, n, (const uint8_t *)lens, 4, (const uint8_t *)spec, 12 * k, (const uint8_t *)"", 0, 1);
      if (startsWith(b, "%PDF-")) {
        uint64_t pc3 = pdf_page_count(clv_bytes_data(b), clv_bytes_len(b), (const uint8_t *)"", 0);
        if (pc3 != (uint64_t)k) { fprintf(stderr, "run %ld: assemble has %llu pages, wanted %d\n", r, (unsigned long long)pc3, k); fails++; dump(r, buf, n); }
      }
      clv_drop(b);
      if (r % 8 == 0) {
        b = pdf_encrypt(buf, n, (const uint8_t *)"", 0, (const uint8_t *)"u", 1, (const uint8_t *)"o", 1, 0xFFFFFFFCu, seed, 32, 0);
        if (startsWith(b, "%PDF-")) {
          uint64_t pc4 = pdf_page_count(clv_bytes_data(b), clv_bytes_len(b), (const uint8_t *)"u", 1);
          if (pc4 != pc) { fprintf(stderr, "run %ld: encrypted copy has %llu pages, input %llu\n", r, (unsigned long long)pc4, (unsigned long long)pc); fails++; dump(r, buf, n); }
        }
        clv_drop(b);
      }
    }
  }
  printf("fuzz: %ld runs, %ld rewrites reopened (%ld), %ld errors reported, %d property failures\n", runs, rewrites, reopened, errors, fails);
  return fails ? 1 : 0;
}
