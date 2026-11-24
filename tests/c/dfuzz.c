// dfuzz: differential fuzzing (built with -fsanitize=address,undefined).
//
//   dfuzz dec  SEED N OUTDIR FILE...   mutated JPEGs: Clever against libjpeg-turbo
//   dfuzz enc  SEED N OUTDIR           random images and settings through both encoders
//   dfuzz zune SEED N OUTDIR FILE...   (with -DWITH_RUST) mutated JPEGs: verdicts of Clever,
//                                      zune-jpeg and jpeg-decoder, each Rust decode in a
//                                      child process
//
// dec: each run takes a seed file and applies 1..4 mutations (bit flips, byte changes,
// truncation, deletion, insertion, duplication of a range, a splice from another seed, a
// change of a header field, of a marker, of a Huffman or quantization table entry). Then:
//   - both decode: the pixels must be identical (for a progressive file whose scans leave
//     coefficient bits uncoded, identical to libjpeg-turbo without block smoothing)
//   - libjpeg-turbo fails: Clever must fail
//   - Clever fails where libjpeg-turbo decodes: counted by Clever's error code. With
//     warnings from libjpeg-turbo it recovered from damage; without, the stream broke one
//     of the strict rules of docs/DESIGN.md that libjpeg-turbo does not check.
//   - Clever decodes where libjpeg-turbo warned: the pixels must still be identical
// A failing input is written to OUTDIR. Inputs that crash a third-party decoder go to
// ~/.clever-security-inbox (see README.md, "Responsible disclosure"), never to OUTDIR.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <setjmp.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <jpeglib.h>
#include "clever_jpeg.h"

#ifdef WITH_RUST
size_t zune_decode(const uint8_t *src, size_t n, uint8_t *dst, size_t cap, uint32_t *w, uint32_t *h);
size_t jpegdec_decode(const uint8_t *src, size_t n, uint8_t *dst, size_t cap, uint32_t *w, uint32_t *h);
#endif

static uint64_t rs;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)(rs >> 11); }
static uint32_t below(uint32_t n) { return n ? rnd() % n : 0; }

typedef struct { struct jpeg_error_mgr pub; jmp_buf jb; } errmgr;
static void on_error(j_common_ptr c) { longjmp(((errmgr *)c->err)->jb, 1); }
static void on_message(j_common_ptr c, int level) { if (level < 0) c->err->num_warnings++; }

#define MAX_PIXELS (4u << 20)

// 0 clean, 1 with warnings, 2 error, 3 too large to test. *out malloc'd RGB.
static int ref_decode(const uint8_t *src, size_t n, uint8_t **out, unsigned *w, unsigned *h, int smooth) {
  struct jpeg_decompress_struct c;
  errmgr em;
  uint8_t *volatile buf = NULL;
  c.err = jpeg_std_error(&em.pub);
  em.pub.error_exit = on_error;
  em.pub.emit_message = on_message;
  if (setjmp(em.jb)) { jpeg_destroy_decompress(&c); free(buf); return 2; }
  jpeg_create_decompress(&c);
  jpeg_mem_src(&c, src, n);
  jpeg_read_header(&c, TRUE);
  if ((uint64_t)c.image_width * c.image_height > MAX_PIXELS) { jpeg_destroy_decompress(&c); return 3; }
  c.out_color_space = JCS_RGB;
  if (!smooth) c.do_block_smoothing = FALSE;
  jpeg_start_decompress(&c);
  *w = c.output_width; *h = c.output_height;
  buf = malloc((size_t)*w * *h * 3 + 1);
  while (c.output_scanline < c.output_height) {
    JSAMPROW row = buf + (size_t)c.output_scanline * *w * 3;
    jpeg_read_scanlines(&c, &row, 1);
  }
  jpeg_finish_decompress(&c);
  int warn = em.pub.num_warnings != 0;
  jpeg_destroy_decompress(&c);
  *out = buf;
  return warn;
}

typedef struct { uint8_t *p; size_t n; } buf_t;

static buf_t slurp(const char *path) {
  buf_t b = { NULL, 0 };
  FILE *f = fopen(path, "rb");
  if (!f) return b;
  fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
  b.p = malloc(len + 1);
  if (fread(b.p, 1, len, f) != (size_t)len) { free(b.p); b.p = NULL; } else b.n = len;
  fclose(f);
  return b;
}

static void save(const char *dir, const char *tag, uint64_t id, const uint8_t *p, size_t n) {
  char path[4096];
  snprintf(path, sizeof path, "%s/%s-%llu.jpg", dir, tag, (unsigned long long)id);
  FILE *f = fopen(path, "wb");
  if (f) { fwrite(p, 1, n, f); fclose(f); }
}

// the offset of the first segment with marker code m, or 0
static size_t find_marker(const uint8_t *p, size_t n, int m) {
  size_t i = 2;
  while (i + 4 <= n) {
    if (p[i] != 0xFF) return 0;
    int c = p[i + 1];
    if (c == m) return i;
    if (c == 0xDA || c == 0xD9) return 0;
    i += 2 + ((size_t)p[i + 2] << 8 | p[i + 3]);
  }
  return 0;
}

// One mutation of (p, *n), capacity cap; `other` is another seed to splice from.
// (a function, not a macro: the index holds a random draw and must be evaluated once)
static uint8_t *at_clamped(uint8_t *p, size_t len, size_t i) { return &p[i < len ? i : len - 1]; }
#define AT(i) (*at_clamped(p, len, (i)))
static void mutate(uint8_t *p, size_t *n, size_t cap, const buf_t *other) {
  size_t len = *n;
  if (len < 4) return;
  static const int markers[] = { 0xC0, 0xC1, 0xC2, 0xC4, 0xDB, 0xDA, 0xDD, 0xE0, 0xEE };
  switch (below(14)) {
    case 0: p[below(len)] ^= (uint8_t)(1u << below(8)); break;
    case 1: p[below(len)] = (uint8_t)rnd(); break;
    case 2: { static const uint8_t v[] = { 0, 1, 0x7F, 0x80, 0xFF, 0xD9, 0xD0, 0xDA, 0xC4, 0x10, 0x11, 0x3F };
              p[below(len)] = v[below(sizeof v)]; break; }
    case 3: *n = 2 + below(len - 2); break;
    case 4: { size_t a = below(len), k = 1 + below(16); if (a + k < len) { memmove(p + a, p + a + k, len - a - k); *n = len - k; } break; }
    case 5: { size_t a = below(len), k = 1 + below(8); if (len + k <= cap) { memmove(p + a + k, p + a, len - a); for (size_t i = 0; i < k; i++) p[a + i] = (uint8_t)rnd(); *n = len + k; } break; }
    case 6: { size_t a = below(len), k = 1 + below(64); if (a + k <= len && len + k <= cap) { memmove(p + a + k, p + a, len - a); *n = len + k; } break; }
    case 7: if (other->n > 4) { size_t a = below(len), b = below(other->n), k = 1 + below(256); if (b + k > other->n) k = other->n - b; if (a + k > len) k = len - a; memcpy(p + a, other->p + b, k); } break;
    case 8: { size_t s = find_marker(p, len, markers[below(3)]); if (s) AT(s + 4 + below(8 + 3 * 3)) = (uint8_t)(below(4) ? below(5) : rnd()); break; }
    case 9: { size_t s = find_marker(p, len, 0xC4); if (s && s + 4 < len) { size_t l = (size_t)p[s + 2] << 8 | p[s + 3]; AT(s + 4 + below((uint32_t)(l < 3 ? 1 : l - 2))) += (uint8_t)(below(3) + 1); } break; }
    case 10: { size_t s = find_marker(p, len, 0xDB); if (s) AT(s + 5 + below(64)) = (uint8_t)(below(2) ? 0 : rnd()); break; }
    case 11: { size_t s = find_marker(p, len, 0xDA); if (s) AT(s + 4 + below(10)) = (uint8_t)(below(3) ? below(64) : rnd()); break; }
    case 12: { size_t s = find_marker(p, len, markers[below(9)]); if (s) AT(s + 2 + below(2)) ^= (uint8_t)(1u << below(8)); break; }
    default: { // in the entropy-coded data
      size_t s = find_marker(p, len, 0xDA); if (s && s + 16 < len) { size_t a = s + 14 + below((uint32_t)(len - s - 14)); if (a < len) p[a] ^= (uint8_t)(1u << below(8)); } break; }
  }
}

static int fuzz_dec(uint64_t seed, long runs, const char *dir, int nseeds, char **paths) {
  buf_t *seeds = calloc(nseeds, sizeof *seeds);
  int ns = 0;
  for (int i = 0; i < nseeds; i++) { buf_t b = slurp(paths[i]); if (b.p && b.n >= 4 && b.n < (1u << 22)) seeds[ns++] = b; }
  if (!ns) { printf("dfuzz dec: no seed\n"); return 1; }
  long same = 0, both_fail = 0, strict_warn = 0, strict_clean = 0, warn_same = 0, fails = 0, skipped = 0, smooth_off = 0;
  long by_code[64] = { 0 }, clean_code[64] = { 0 };
  for (long r = 0; r < runs; r++) {
    const buf_t *s = &seeds[below(ns)];
    size_t cap = s->n + 1024, n = s->n;
    uint8_t *p = malloc(cap);
    memcpy(p, s->p, n);
    int k = 1 + below(4);
    for (int i = 0; i < k; i++) mutate(p, &n, cap, &seeds[below(ns)]);
    // an exact-size copy, so that a read past the end is seen by ASan
    uint8_t *q = malloc(n ? n : 1); memcpy(q, p, n); free(p);
    uint8_t *ref = NULL; unsigned w = 0, h = 0;
    int rr = ref_decode(q, n, &ref, &w, &h, 1);
    if (rr == 3) { skipped++; free(q); continue; }
    uint8_t info[64];
    uint64_t wsn = clever_jpeg_decode_ws_size(q, n);
    uint64_t cr = wsn; uint8_t *out = NULL; size_t on = 0;
    if (!clever_jpeg_is_error(wsn) && !clever_jpeg_is_error(clever_jpeg_info(q, n, info, 64))) {
      uint64_t iw, ih; memcpy(&iw, info, 8); memcpy(&ih, info + 8, 8);
      if (iw * ih > MAX_PIXELS || wsn > (1ull << 31)) { skipped++; free(q); free(ref); continue; }
      on = (size_t)iw * ih * 3;
      out = malloc(on ? on : 1);
      uint8_t *ws = malloc(wsn);
      memset(ws, (int)r, wsn);
      cr = clever_jpeg_decode(out, on, q, n, 0, ws, wsn);
      free(ws);
    }
    int cerr = clever_jpeg_is_error(cr);
    unsigned code = (unsigned)clever_jpeg_error_code(cr) & 63;
    if (rr == 2) {
      if (cerr) both_fail++;
      else { fails++; printf("FAIL run %ld: libjpeg-turbo rejects, Clever accepts\n", r); save(dir, "accept", seed * 1000003 + r, q, n); }
    } else if (cerr) {
      if (rr == 1) { strict_warn++; by_code[code]++; } else { strict_clean++; clean_code[code]++; if (getenv("DFUZZ_KEEP_STRICT")) { char tag[32]; snprintf(tag, sizeof tag, "strict%u", code); save(dir, tag, seed * 1000003 + r, q, n); } }
    } else {
      int ok = on == (size_t)w * h * 3 && !memcmp(out, ref, on);
      if (!ok && on == (size_t)w * h * 3) {
        uint8_t *ref2 = NULL;
        if (ref_decode(q, n, &ref2, &w, &h, 0) <= 1 && ref2 && !memcmp(out, ref2, on)) { ok = 1; smooth_off++; }
        free(ref2);
      }
      if (ok) { if (rr == 1) warn_same++; else same++; }
      else if (rr == 1) {
        // libjpeg-turbo recovered from something Clever does not see as damage
        fails++; printf("FAIL run %ld: libjpeg-turbo warns, Clever accepts with other pixels\n", r); save(dir, "warn", seed * 1000003 + r, q, n);
      } else { fails++; printf("FAIL run %ld: pixels differ (%ux%u)\n", r, w, h); save(dir, "differ", seed * 1000003 + r, q, n); }
    }
    free(out); free(ref); free(q);
  }
  printf("dfuzz dec: %ld runs: %ld identical, %ld rejected by both, %ld Clever-only rejections of streams libjpeg-turbo warns about, "
         "%ld of streams it decodes silently, %ld accepted by both with a libjpeg-turbo warning (identical pixels), %ld skipped (size), %ld FAILED\n",
         runs, same, both_fail, strict_warn, strict_clean, warn_same, skipped, fails);
  printf("  Clever-only rejections by error code (libjpeg-turbo warned / silent):");
  for (int c = 0; c < 64; c++) if (by_code[c] || clean_code[c]) printf(" %d: %ld/%ld", c, by_code[c], clean_code[c]);
  printf("\n  (%ld compared with block smoothing off)\n", smooth_off);
  return fails != 0;
}

static unsigned long ref_encode(const uint8_t *px, int w, int h, int fmt, int q, int sub, int ri, uint8_t **out) {
  struct jpeg_compress_struct c; struct jpeg_error_mgr em;
  unsigned long n = 0; *out = NULL;
  c.err = jpeg_std_error(&em);
  jpeg_create_compress(&c);
  jpeg_mem_dest(&c, out, &n);
  c.image_width = w; c.image_height = h;
  c.input_components = fmt == 0 ? 3 : fmt == 1 ? 4 : 1;
  c.in_color_space = fmt == 0 ? JCS_RGB : fmt == 1 ? JCS_EXT_RGBA : JCS_GRAYSCALE;
  jpeg_set_defaults(&c);
  jpeg_set_quality(&c, q, TRUE);
  if (fmt != 2) { c.comp_info[0].h_samp_factor = sub == 0 ? 1 : 2; c.comp_info[0].v_samp_factor = sub == 2 ? 2 : 1; }
  c.restart_interval = ri;
  jpeg_start_compress(&c, TRUE);
  size_t rb = (size_t)w * c.input_components;
  while (c.next_scanline < c.image_height) { JSAMPROW row = (JSAMPROW)(px + c.next_scanline * rb); jpeg_write_scanlines(&c, &row, 1); }
  jpeg_finish_compress(&c);
  jpeg_destroy_compress(&c);
  return n;
}

static int fuzz_enc(uint64_t seed, long runs, const char *dir) {
  long fails = 0;
  for (long r = 0; r < runs; r++) {
    int w = 1 + below(below(8) ? 80 : 400), h = 1 + below(below(8) ? 80 : 300);
    int fmt = below(3), ch = fmt == 0 ? 3 : fmt == 1 ? 4 : 1, q = 1 + below(100), sub = below(3), ri = below(3) ? 0 : 1 + below(40);
    size_t pn = (size_t)w * h * ch;
    uint8_t *px = malloc(pn);
    int kind = below(5);
    for (size_t i = 0; i < pn; i++)
      px[i] = kind == 0 ? (uint8_t)rnd() : kind == 1 ? (uint8_t)(i * 7 / ch) : kind == 2 ? (uint8_t)((rnd() & 1) * 255)
            : kind == 3 ? (uint8_t)(128 + (int)(rnd() % 9) - 4) : (uint8_t)((i / ch % w) * 255 / w);
    uint8_t *ref; unsigned long rn = ref_encode(px, w, h, fmt, q, sub, ri, &ref);
    uint64_t wsn = clever_jpeg_encode_ws_size(w, h, fmt, sub), bound = clever_jpeg_encode_bound(w, h, fmt, sub);
    uint8_t *ws = malloc(wsn), *out = malloc(bound);
    memset(ws, (int)r, wsn);
    uint64_t n = clever_jpeg_encode(out, bound, px, pn, w, h, fmt, q, sub, ri, ws, wsn);
    if (clever_jpeg_is_error(n) || n != rn || memcmp(out, ref, rn)) {
      fails++; printf("FAIL run %ld: %dx%d fmt %d q %d sub %d ri %d kind %d: files differ\n", r, w, h, fmt, q, sub, ri, kind);
      save(dir, "enc-ref", seed * 1000003 + r, ref, rn);
    }
    free(ws); free(out); free(ref); free(px);
  }
  printf("dfuzz enc: %ld runs, %ld identical to libjpeg-turbo, %ld FAILED\n", runs, runs - fails, fails);
  return fails != 0;
}

#ifdef WITH_RUST
// A Rust decode in a child: 0 decoded, 1 rejected, 2 the child died (a crash or an abort).
static int in_child(int which, const uint8_t *q, size_t n) {
  fflush(stdout);
  pid_t pid = fork();
  if (pid == 0) {
    static uint8_t sink[1 << 24];
    uint32_t w = 0, h = 0;
    alarm(10);
    size_t r = which ? jpegdec_decode(q, n, sink, sizeof sink, &w, &h) : zune_decode(q, n, sink, sizeof sink, &w, &h);
    _exit(r != 0 ? 0 : 1);
  }
  int st = 0;
  waitpid(pid, &st, 0);
  if (WIFEXITED(st)) return WEXITSTATUS(st) == 0 ? 0 : 1;
  return 2;
}

static void inbox(const char *name, uint64_t id, const uint8_t *p, size_t n) {
  const char *home = getenv("HOME");
  char path[4096];
  snprintf(path, sizeof path, "%s/.clever-security-inbox", home ? home : ".");
  mkdir(path, 0700); chmod(path, 0700);
  snprintf(path, sizeof path, "%s/.clever-security-inbox/clever-jpeg-%s-%llu.jpg", home ? home : ".", name, (unsigned long long)id);
  FILE *f = fopen(path, "wb");
  if (f) { fwrite(p, 1, n, f); fclose(f); chmod(path, 0600); }
}

static int fuzz_zune(uint64_t seed, long runs, const char *dir, int nseeds, char **paths) {
  (void)dir;
  buf_t *seeds = calloc(nseeds, sizeof *seeds);
  int ns = 0;
  for (int i = 0; i < nseeds; i++) { buf_t b = slurp(paths[i]); if (b.p && b.n >= 4 && b.n < (1u << 20)) seeds[ns++] = b; }
  if (!ns) { printf("dfuzz zune: no seed\n"); return 1; }
  long agree[2] = { 0, 0 }, c_only[2] = { 0, 0 }, r_only[2] = { 0, 0 }, died[2] = { 0, 0 };
  for (long r = 0; r < runs; r++) {
    const buf_t *s = &seeds[below(ns)];
    size_t cap = s->n + 1024, n = s->n;
    uint8_t *p = malloc(cap);
    memcpy(p, s->p, n);
    int k = 1 + below(3);
    for (int i = 0; i < k; i++) mutate(p, &n, cap, &seeds[below(ns)]);
    uint8_t *q = malloc(n ? n : 1); memcpy(q, p, n); free(p);
    uint64_t wsn = clever_jpeg_decode_ws_size(q, n);
    int cok = 0;
    uint8_t info[64];
    if (!clever_jpeg_is_error(wsn) && wsn < (1ull << 30) && !clever_jpeg_is_error(clever_jpeg_info(q, n, info, 64))) {
      uint64_t iw, ih; memcpy(&iw, info, 8); memcpy(&ih, info + 8, 8);
      if (iw * ih <= MAX_PIXELS) {
        uint8_t *out = malloc(iw * ih * 3 + 1), *ws = malloc(wsn);
        cok = !clever_jpeg_is_error(clever_jpeg_decode(out, iw * ih * 3, q, n, 0, ws, wsn));
        free(out); free(ws);
      }
    }
    for (int which = 0; which < 2; which++) {
      int rr = in_child(which, q, n);
      if (rr == 2) { died[which]++; inbox(which ? "jpeg-decoder" : "zune-jpeg", seed * 1000003 + r, q, n); }
      else if ((rr == 0) == cok) agree[which]++;
      else if (cok) c_only[which]++;
      else r_only[which]++;
    }
    free(q);
  }
  static const char *names[2] = { "zune-jpeg", "jpeg-decoder" };
  for (int which = 0; which < 2; which++)
    printf("dfuzz zune: %ld runs against %s: %ld same verdict, %ld decoded only by Clever, %ld only by %s, %ld where the %s process died\n",
           runs, names[which], agree[which], c_only[which], r_only[which], names[which], died[which], names[which]);
  return 0;
}
#endif

int main(int argc, char **argv) {
  if (argc < 5) { fprintf(stderr, "usage: dfuzz dec|enc|zune SEED N OUTDIR [FILE...]\n"); return 2; }
  uint64_t seed = strtoull(argv[2], NULL, 10);
  long runs = atol(argv[3]);
  rs = seed * 0x9E3779B97F4A7C15ull + 0x2545F4914F6CDD1Dull;
  for (int i = 0; i < 8; i++) rnd();
  if (!strcmp(argv[1], "dec")) return fuzz_dec(seed, runs, argv[4], argc - 5, argv + 5);
  if (!strcmp(argv[1], "enc")) return fuzz_enc(seed, runs, argv[4]);
#ifdef WITH_RUST
  if (!strcmp(argv[1], "zune")) return fuzz_zune(seed, runs, argv[4], argc - 5, argv + 5);
#endif
  fprintf(stderr, "dfuzz: unknown mode %s\n", argv[1]);
  return 2;
}
