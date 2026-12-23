// Differential fuzzing of two builds of the library (shared objects made from two versions of the
// generated C): every export of both must return the same bytes on every file and every mutation.
//   diff REF.dylib NEW.dylib SEED RUNS FILE...
// Used when the parser or writer is optimized: the reference is the build before the change.
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pdf.h"

typedef struct {
  __typeof__(&pdf_page_count) count; __typeof__(&pdf_info) info, fonts, atts, xmp; __typeof__(&pdf_attachment) att;
  __typeof__(&pdf_rewrite) rewrite; __typeof__(&pdf_assemble) assemble; __typeof__(&pdf_encrypt) encrypt;
  __typeof__(&clv_bytes_data) data; __typeof__(&clv_bytes_len) len; __typeof__(&clv_drop) drop;
} Lib;
static void *sym(void *h, const char *n) { void *p = dlsym(h, n); if (!p) { fprintf(stderr, "no %s\n", n); exit(2); } return p; }
static Lib load(const char *p) {
  void *h = dlopen(p, RTLD_NOW | RTLD_LOCAL); if (!h) { fprintf(stderr, "%s\n", dlerror()); exit(2); }
  Lib l; l.count = sym(h, "pdf_page_count"); l.info = sym(h, "pdf_info"); l.fonts = sym(h, "pdf_fonts");
  l.atts = sym(h, "pdf_attachments"); l.xmp = sym(h, "pdf_xmp"); l.att = sym(h, "pdf_attachment");
  l.rewrite = sym(h, "pdf_rewrite"); l.assemble = sym(h, "pdf_assemble"); l.encrypt = sym(h, "pdf_encrypt");
  l.data = sym(h, "clv_bytes_data"); l.len = sym(h, "clv_bytes_len"); l.drop = sym(h, "clv_drop"); return l;
}
static uint64_t rs;
static uint64_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
static const char *toks[] = {"<<", ">>", "[", "]", "(", ")", "<", ">", "obj", "endobj", "stream", "endstream", " 0 R", "R",
  "/Length", "/Kids", "/Pages", "/Type/Page", "/Filter/FlateDecode", "xref", "trailer", "startxref", "999999999", "-1", "%",
  "\\", "0", "1 0 obj", "/Prev 0", "/Root 1 0 R", "/Count 99999999", "/W[1 4 2]", "/N 9999", "null", "true", "%c\n", "+1", ".5",
  "\r\n", "\n", " ", "\0", "/", "//", "{", "}", "/Rotate 90", "/Parent", "/Contents", "4294967296 0 R", "00000000000000000001"};
static long fails = 0, checks = 0, good = 0;
static const unsigned char *cb; static size_t cn; static long cr; static const char *cf;
static void bad(const char *what) {
  char name[64]; snprintf(name, sizeof name, "diff-fail-%ld.pdf", cr);
  FILE *o = fopen(name, "wb"); if (o) { fwrite(cb, 1, cn, o); fclose(o); }
  fprintf(stderr, "run %ld (%s): %s differs, input in %s\n", cr, cf, what, name);
  if (++fails > 10) exit(1);
}
static void same(Lib *a, clv_block *x, Lib *b, clv_block *y, const char *what) {
  uint64_t n = a->len(x), m = b->len(y); checks++;
  if (n && a->data(x)[0] != '!') good++;
  if (n != m || memcmp(a->data(x), b->data(y), n)) bad(what);
  a->drop(x); b->drop(y);
}
int main(int argc, char **argv) {
  if (argc < 6) { fprintf(stderr, "usage: diff REF NEW SEED RUNS FILE...\n"); return 2; }
  Lib A = load(argv[1]), B = load(argv[2]); rs = strtoull(argv[3], 0, 10) * 2 + 1; long runs = atol(argv[4]);
  int nf = argc - 5; static unsigned char buf[1 << 24]; const uint8_t *pw = (const uint8_t *)"us";
  uint8_t seed[32]; for (int i = 0; i < 32; i++) seed[i] = (uint8_t)(i * 7);
  unsigned char **fs = malloc(nf * sizeof *fs); size_t *ns = malloc(nf * sizeof *ns);
  for (int i = 0; i < nf; i++) {
    FILE *f = fopen(argv[5 + i], "rb"); if (!f) { perror(argv[5 + i]); return 2; }
    fs[i] = malloc(1 << 23); ns[i] = fread(fs[i], 1, 1 << 23, f); fclose(f);
  }
  for (long r = -nf; r < runs; r++) {   // first every file unchanged
    int fi = r < 0 ? (int)(r + nf) : (int)(rnd() % nf); size_t n = ns[fi]; memcpy(buf, fs[fi], n);
    int muts = r < 0 ? 0 : 1 + rnd() % 6;
    for (int m = 0; m < muts && n > 0; m++) {
      size_t at = rnd() % n;
      if (rnd() % 3 == 0) { size_t w = n < 600 ? n : 600; at = n - 1 - rnd() % w; }   // the trailer and table
      switch (rnd() % 7) {
        case 0: buf[at] ^= 1 << (rnd() % 8); break;
        case 1: buf[at] = (unsigned char)rnd(); break;
        case 2: buf[at] = "()<>[]{}/% \n\r0123456789"[rnd() % 24]; break;
        case 3: { size_t l = rnd() % 64; if (at + l > n) l = n - at; memmove(buf + at, buf + at + l, n - at - l); n -= l; break; }
        case 4: { size_t l = rnd() % 64; if (at + l > n) l = n - at; memmove(buf + at + l, buf + at, n - at); n += l; break; }
        case 5: if (rnd() % 8 == 0) n = at; break;
        case 6: { const char *t = toks[rnd() % (sizeof toks / sizeof *toks)]; size_t l = strlen(t); if (!l) l = 1;
                  memmove(buf + at + l, buf + at, n - at); memcpy(buf + at, t, l); n += l; break; }
      }
    }
    unsigned char *in = malloc(n ? n : 1); memcpy(in, buf, n);   // exact size: over-reads show under ASan
    cb = in; cn = n; cr = r; cf = argv[5 + fi];
    size_t pl = rnd() % 4 == 0 ? 2 : 0;
    uint64_t pc = A.count(in, n, pw, pl); checks++;
    if (B.count(in, n, pw, pl) != pc) bad("count");
    same(&A, A.info(in, n, pw, pl), &B, B.info(in, n, pw, pl), "info");
    same(&A, A.fonts(in, n, pw, pl), &B, B.fonts(in, n, pw, pl), "fonts");
    same(&A, A.atts(in, n, pw, pl), &B, B.atts(in, n, pw, pl), "attachments");
    same(&A, A.xmp(in, n, pw, pl), &B, B.xmp(in, n, pw, pl), "xmp");
    same(&A, A.att(in, n, pw, pl, 0), &B, B.att(in, n, pw, pl, 0), "attachment");
    uint32_t fl = r < 0 ? 1 : (uint32_t)(rnd() % 8);
    same(&A, A.rewrite(in, n, pw, pl, fl), &B, B.rewrite(in, n, pw, pl, fl), "rewrite");
    if (r < 0) same(&A, A.rewrite(in, n, pw, pl, 0), &B, B.rewrite(in, n, pw, pl, 0), "rewrite0");
    if (pc > 0 && pc < 100000) {
      uint32_t spec[3 * 200], lens[2] = {(uint32_t)n, (uint32_t)n}; int k = 0;
      for (; k < 200 && k < (int)(2 * pc); k++) { spec[3 * k] = 1; spec[3 * k + 1] = (uint32_t)((k * 7) % pc); spec[3 * k + 2] = 90 * (k % 5); }
      fl = (uint32_t)(rnd() % 16);
      same(&A, A.assemble(in, n, (uint8_t *)lens, 4, (uint8_t *)spec, 12 * k, pw, pl, fl), &B, B.assemble(in, n, (uint8_t *)lens, 4, (uint8_t *)spec, 12 * k, pw, pl, fl), "assemble");
      unsigned char *two = malloc(2 * n); memcpy(two, in, n); memcpy(two + n, in, n);
      for (int j = 0; j < k; j += 2) spec[3 * j] = 2;
      same(&A, A.assemble(two, 2 * n, (uint8_t *)lens, 8, (uint8_t *)spec, 12 * k, pw, pl, fl), &B, B.assemble(two, 2 * n, (uint8_t *)lens, 8, (uint8_t *)spec, 12 * k, pw, pl, fl), "merge");
      free(two);
    }
    if (r % 4 == 0) same(&A, A.encrypt(in, n, pw, pl, pw, 2, pw, 1, 0xFFFFFFFC, seed, 32, 0), &B, B.encrypt(in, n, pw, pl, pw, 2, pw, 1, 0xFFFFFFFC, seed, 32, 0), "encrypt");
    free(in);
  }
  printf("%ld comparisons (%ld of successful results), %ld differences\n", checks, good, fails);
  return fails != 0;
}
