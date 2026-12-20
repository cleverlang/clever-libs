/* Differential fuzzing, in process; run it under ASan/UBSan too (tests/run.sh does).
 *
 *   dfuzz png SEED ITERS OUTDIR FILE.png...   mutated PNGs: Clever against libpng
 *   dfuzz zlib SEED ITERS OUTDIR FILE.png...  mutated zlib streams (the files' IDAT data and
 *                                             synthetic ones): Clever against zlib's inflate
 *   dfuzz enc SEED ITERS OUTDIR               random images through clever_png_encode, then
 *                                             libpng and Clever must decode them back
 *
 * png: each mutant (bit flips, byte overwrites, inserts, deletes, truncation, splices of
 * two files, and chunk-aware edits: a chunk's length, type or data changed, chunks moved,
 * repeated or dropped, IHDR fields changed, bytes inside the zlib stream changed) gets, in
 * most iterations, its CRCs repaired so the edit reaches the parser and the inflater. Both
 * decode it (FMT_RAW / libpng's default output, user limits lifted) unless its image is
 * over 64 MiB (then only Clever runs, with a 64 MiB workspace, and must reject it or decode
 * it into 64 MiB). Verdicts:
 *   - both decode: the bytes must be identical;
 *   - only libpng decodes: Clever's rejection must be one of its strict rules
 *     (docs/DESIGN.md), checked here: every CRC (an ancillary chunk's: libpng warns), chunk
 *     order and PLTE/tRNS validity (libpng ignores the chunk), IHDR first (libpng lets an
 *     unknown ancillary chunk come before it), IEND empty and last with nothing after it,
 *     unknown critical chunks rejected wherever they are, palette indices inside PLTE, distances inside the CINFO window, and the zlib
 *     stream valid to its end, Adler-32 included, and exactly as long as the image (libpng
 *     stops reading once it has the rows: an error past that point is only a warning);
 *   - only Clever decodes, or a crash: a failure.
 * zlib: both inflate with ample output, half the runs the zlib stream (uncompress), half
 * the raw DEFLATE stream inside it (inflate, windowBits -15); both succeed with the same
 * bytes, or both fail, or only Clever fails because of trailing bytes (zlib ignores them).
 * Disagreements are written to OUTDIR (at most 2,000 files). Exit 1 on any failure.
 */
#include <png.h>
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include "png_clever.h"

static uint64_t rs;
static uint64_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }

static uint8_t *slurp(const char *path, size_t *n) {
  FILE *f = fopen(path, "rb");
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

static long saved = 0;
static void save(const char *dir, const char *tag, const uint8_t *b, size_t n) {
  if (saved >= 2000) return;
  char path[4096];
  snprintf(path, sizeof path, "%s/%s-%ld.bin", dir, tag, saved++);
  FILE *o = fopen(path, "wb");
  if (o) { fwrite(b, 1, n, o); fclose(o); }
}

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }

/* ---------------------------------------------------------------- libpng */

typedef struct { const uint8_t *p; size_t n, at; } reader;
static void rd(png_structp png, png_bytep out, png_size_t k) {
  reader *r = png_get_io_ptr(png);
  if (k > r->n - r->at) png_error(png, "read past the end");
  memcpy(out, r->p + r->at, k);
  r->at += k;
}
static void on_error(png_structp png, png_const_charp msg) { (void)msg; longjmp(png_jmpbuf(png), 1); }
static void on_warning(png_structp png, png_const_charp msg) { (void)png; (void)msg; }

#define BIG ((size_t)64 << 20)

/* 0: decoded into *out (*outn bytes); 1: rejected; 2: too large to try (over BIG) */
static int libpng_decode(const uint8_t *buf, size_t n, uint8_t **out, size_t *outn) {
  png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, on_error, on_warning);
  png_infop info = png_create_info_struct(png);
  uint8_t *volatile img = NULL;
  png_bytep *volatile rows = NULL;
  if (setjmp(png_jmpbuf(png))) { free(img); free(rows); png_destroy_read_struct(&png, &info, NULL); return 1; }
  reader r = {buf, n, 0};
  png_set_read_fn(png, &r, rd);
  png_set_user_limits(png, 0x7fffffff, 0x7fffffff);
  png_read_info(png, info);
  png_set_interlace_handling(png);
  png_read_update_info(png, info);
  size_t rb = png_get_rowbytes(png, info), h = png_get_image_height(png, info);
  if (h == 0 || rb > BIG / h) { png_destroy_read_struct(&png, &info, NULL); return 2; }
  img = calloc(rb * h + 1, 1);
  rows = malloc(sizeof(png_bytep) * h);
  for (size_t y = 0; y < h; y++) rows[y] = img + y * rb;
  png_read_image(png, rows);
  png_read_end(png, NULL);
  free(rows);
  png_destroy_read_struct(&png, &info, NULL);
  *out = img;
  *outn = rb * h;
  return 0;
}

/* The zlib stream of the IDAT chunks, inflated by zlib's streaming inflate as libpng drives
 * it: does it produce `need` bytes before it stops (error, end or input exhausted)? */
static int zlib_produces(const uint8_t *buf, size_t n, size_t need) {
  uint8_t *z = malloc(n + 1);
  size_t zn = 0;
  for (size_t p = 8; p + 12 <= n;) {
    uint32_t len = be32(buf + p);
    if (len > n - p - 12) break;
    if (memcmp(buf + p + 4, "IDAT", 4) == 0) { memcpy(z + zn, buf + p + 8, len); zn += len; }
    p += 12 + (size_t)len;
  }
  uint8_t *out = malloc(need + 1);
  z_stream s;
  memset(&s, 0, sizeof s);
  inflateInit2(&s, 0);   /* the window CINFO declares, as libpng asks for */
  s.next_in = z; s.avail_in = (uInt)zn; s.next_out = out; s.avail_out = (uInt)need;
  inflate(&s, Z_SYNC_FLUSH);
  int ok = s.total_out == need;
  inflateEnd(&s);
  free(z); free(out);
  return ok;
}

/* the error codes of Clever's strict rules (clever_png.h): each may reject an image libpng
 * decodes */
enum {
  E_DST = 1, E_WS = 2, E_ZLIB_HEADER = 10, E_DICT = 11, E_BTYPE = 12, E_STORED = 13, E_TOO_MANY = 14,
  E_PRECODE = 15, E_REPEAT = 16, E_NO_EOB = 17, E_LITLEN_CODE = 18, E_DIST_CODE = 19, E_BAD_LITLEN = 20,
  E_BAD_DIST = 21, E_TOO_FAR = 22, E_WINDOW = 23, E_TRUNC = 24, E_ADLER = 25, E_TRAILING = 26,
  E_SIG = 40, E_CHUNK_TRUNC = 41, E_CHUNK_LEN = 42, E_CRC = 43, E_CHUNK_TYPE = 44, E_IHDR = 45,
  E_ORDER = 46, E_PLTE = 47, E_TRNS = 48, E_NO_IDAT = 49, E_NO_IEND = 50, E_IMAGE_SIZE = 51,
  E_FILTER = 52, E_PALETTE = 53, E_TOO_LARGE = 54
};

static long strict_by[64];

/* Is Clever's rejection (code c) of an image libpng decodes one of the strict rules? */
static int strict_ok(uint64_t c, const uint8_t *buf, size_t n, size_t fsize_hint) {
  (void)fsize_hint;
  switch (c) {
    case E_CRC: case E_ORDER: case E_PLTE: case E_TRNS: case E_NO_IEND: case E_PALETTE: case E_CHUNK_TYPE:
    case E_IHDR:       /* IHDR first: libpng lets unknown ancillary chunks precede it */
    case E_CHUNK_LEN:  /* a chunk's length right for its type: libpng only warns on a non-empty IEND */
      return 1;
    case E_WINDOW: case E_ADLER: case E_TRAILING: case E_IMAGE_SIZE:
      return 1;
    case E_BAD_LITLEN: case E_BAD_DIST: case E_TOO_FAR: case E_TRUNC: case E_BTYPE: case E_STORED:
    case E_TOO_MANY: case E_PRECODE: case E_REPEAT: case E_NO_EOB: case E_LITLEN_CODE: case E_DIST_CODE: {
      /* a stream error libpng does not see: only after the image's rows (libpng reads no
       * further, and an error at the end is a warning to it) */
      uint8_t info[64];
      if (clever_png_is_error(clever_png_info(buf, n, info, 64))) return 0;
      /* the filtered size: RAW size + one filter byte per row of each pass, from Clever's
       * own geometry, recomputed here independently from IHDR */
      uint64_t w = be32(buf + 16), h = be32(buf + 20), d = buf[24], ct = buf[25], il = buf[28];
      uint64_t ch = ct == 2 ? 3 : ct == 4 ? 2 : ct == 6 ? 4 : 1, bits = ch * d, fs = 0;
      static const int x0[7] = {0, 4, 0, 2, 0, 1, 0}, y0[7] = {0, 0, 4, 0, 2, 0, 1}, dx[7] = {8, 8, 4, 4, 2, 2, 1}, dy[7] = {8, 8, 8, 4, 4, 2, 2};
      if (!il) fs = h * ((w * bits + 7) / 8 + 1);
      else for (int p = 0; p < 7; p++) {
        uint64_t pw = w > (uint64_t)x0[p] ? (w - x0[p] + dx[p] - 1) / dx[p] : 0, ph = h > (uint64_t)y0[p] ? (h - y0[p] + dy[p] - 1) / dy[p] : 0;
        if (pw && ph) fs += ph * ((pw * bits + 7) / 8 + 1);
      }
      return zlib_produces(buf, n, (size_t)fs);
    }
    default:
      return 0;
  }
}

/* ---------------------------------------------------------------- mutations */

typedef struct { uint8_t *b; size_t n; } blob;

static void fix_crcs(uint8_t *m, size_t n) {
  for (size_t p = 8; p + 12 <= n;) {
    uint32_t len = be32(m + p);
    if (len > n - p - 12) break;
    put32(m + p + 8 + len, (uint32_t)crc32(0, m + p + 4, len + 4));
    p += 12 + (size_t)len;
  }
}

/* the offsets of up to 64 chunks */
static int chunks(const uint8_t *m, size_t n, size_t *at) {
  int k = 0;
  for (size_t p = 8; p + 12 <= n && k < 64;) {
    uint32_t len = be32(m + p);
    if (len > n - p - 12) break;
    at[k++] = p;
    p += 12 + (size_t)len;
  }
  return k;
}

static size_t mutate(uint8_t *m, size_t n, size_t cap, blob *fs, int nf) {
  int kinds = 1 + (int)(rnd() % 3);
  for (int k = 0; k < kinds; k++) {
    uint64_t op = rnd() % 16;
    size_t at = n ? (size_t)(rnd() % n) : 0;
    size_t ch[64];
    int nc = chunks(m, n, ch);
    if (op <= 2 && n) m[at] ^= (uint8_t)(1u << (rnd() % 8));
    else if (op == 3 && n) m[at] = (uint8_t)rnd();
    else if (op == 4 && n > 1) n = 1 + (size_t)(rnd() % (n - 1));
    else if (op == 5 && n + 16 < cap) {
      size_t k2 = 1 + (size_t)(rnd() % 16);
      memmove(m + at + k2, m + at, n - at);
      for (size_t j = 0; j < k2; j++) m[at + j] = (uint8_t)rnd();
      n += k2;
    } else if (op == 6 && n > 2) {
      size_t k2 = 1 + (size_t)(rnd() % (n - at < 16 ? n - at : 16));
      if (at + k2 <= n) { memmove(m + at, m + at + k2, n - at - k2); n -= k2; }
    } else if (op == 7 && nf > 1) {                       /* splice: our head, another's tail */
      blob *o = &fs[rnd() % (uint64_t)nf];
      size_t from = o->n ? (size_t)(rnd() % o->n) : 0;
      size_t take = o->n - from;
      if (at + take > cap) take = cap - at;
      memcpy(m + at, o->b + from, take);
      n = at + take;
    } else if (op == 8 && nc > 0) {                       /* a chunk's length */
      size_t c = ch[rnd() % (uint64_t)nc];
      uint32_t v = be32(m + c);
      put32(m + c, rnd() % 4 == 0 ? (uint32_t)rnd() : v + (uint32_t)(rnd() % 9) - 4);
    } else if (op == 9 && nc > 0) {                       /* a chunk's type */
      size_t c = ch[rnd() % (uint64_t)nc];
      static const char *types[] = {"IHDR", "PLTE", "IDAT", "IEND", "tRNS", "gAMA", "tEXt", "IDAx", "abcd", "ABCD", "iCCP", "aBcD"};
      memcpy(m + c + 4, types[rnd() % 12], 4);
    } else if (op == 10 && nc > 1) {                      /* move a chunk elsewhere */
      size_t c = ch[rnd() % (uint64_t)nc], len = 12 + (size_t)be32(m + c);
      uint8_t *tmp = malloc(len);
      memcpy(tmp, m + c, len);
      memmove(m + c, m + c + len, n - c - len);
      n -= len;
      size_t to = ch[rnd() % (uint64_t)nc];
      if (to > n) to = n;
      memmove(m + to + len, m + to, n - to);
      memcpy(m + to, tmp, len);
      n += len;
      free(tmp);
    } else if (op == 11 && nc > 0) {                      /* repeat a chunk */
      size_t c = ch[rnd() % (uint64_t)nc], len = 12 + (size_t)be32(m + c);
      if (n + len < cap) { memmove(m + c + len, m + c, n - c); n += len; }
    } else if (op == 12 && nc > 1) {                      /* drop a chunk */
      size_t c = ch[1 + rnd() % (uint64_t)(nc - 1)], len = 12 + (size_t)be32(m + c);
      memmove(m + c, m + c + len, n - c - len);
      n -= len;
    } else if (op == 13 && n >= 33) {                     /* an IHDR field */
      int f = (int)(rnd() % 7);
      if (f == 0) put32(m + 16, rnd() % 2 ? (uint32_t)(rnd() % 70000) : (uint32_t)rnd());
      else if (f == 1) put32(m + 20, rnd() % 2 ? (uint32_t)(rnd() % 70000) : (uint32_t)rnd());
      else m[22 + f] = (uint8_t)(rnd() % 3 == 0 ? rnd() : rnd() % 17);
    } else if (op >= 14 && nc > 0) {                      /* inside the zlib stream */
      for (int t = 0; t < nc; t++) {
        size_t c = ch[(t + rnd()) % (uint64_t)nc];
        uint32_t len = be32(m + c);
        if (memcmp(m + c + 4, "IDAT", 4) == 0 && len > 0) {
          size_t j = c + 8 + (size_t)(rnd() % len);
          if (rnd() % 2) m[j] ^= (uint8_t)(1u << (rnd() % 8)); else m[j] = (uint8_t)rnd();
          break;
        }
      }
    }
  }
  if (rnd() % 4 != 0) fix_crcs(m, n);
  return n;
}

/* ---------------------------------------------------------------- modes */

static int fuzz_png(long iters, const char *outdir, blob *fs, int nf) {
  long both_ok = 0, both_err = 0, strict = 0, bad = 0, large = 0;
  uint64_t wsz_max = BIG + (BIG >> 1);
  uint8_t *ws = malloc(wsz_max), *dst = malloc(BIG + 1);
  for (long it = 0; it < iters; it++) {
    blob *f = &fs[rnd() % (uint64_t)nf];
    size_t cap = f->n * 2 + 4096;
    uint8_t *m = malloc(cap);
    memcpy(m, f->b, f->n);
    size_t n = mutate(m, f->n, cap, fs, nf);
    uint8_t *want = NULL;
    size_t wn = 0;
    int l = libpng_decode(m, n, &want, &wn);
    uint64_t need = clever_png_decode_ws_size(m, n, 0);
    uint64_t r;
    uint8_t info[64];
    uint64_t raw = 0;
    if (!clever_png_is_error(clever_png_info(m, n, info, 64))) memcpy(&raw, info + 40, 8);
    if (clever_png_is_error(need)) r = need;
    else if (need > wsz_max || raw > BIG) r = clever_png_decode(dst, BIG, m, n, 0, ws, need > wsz_max ? wsz_max : need);
    else r = clever_png_decode(dst, raw, m, n, 0, ws, need);
    int c_ok = !clever_png_is_error(r);
    if (l == 2) {
      /* too large for the harness: Clever may decode it only if it fit */
      large++;
      if (c_ok && raw > BIG) { printf("FAIL large image decoded\n"); bad++; save(outdir, "WRONG-large", m, n); }
    } else if (l == 0 && c_ok) {
      if (r != wn || memcmp(dst, want, wn)) { printf("FAIL: both decode, bytes differ\n"); bad++; save(outdir, "WRONG-bytes", m, n); }
      else both_ok++;
    } else if (l != 0 && !c_ok) both_err++;
    else if (l == 0 && !c_ok) {
      uint64_t code = clever_png_error_code(r);
      if (code < 64 && strict_ok(code, m, n, 0)) { strict++; strict_by[code]++; }
      else { printf("FAIL: libpng decodes, Clever rejects (%llu)\n", (unsigned long long)code); bad++; save(outdir, "WRONG-reject", m, n); }
    } else {
      printf("FAIL: Clever decodes, libpng rejects\n"); bad++; save(outdir, "WRONG-accept", m, n);
    }
    free(want);
    free(m);
  }
  printf("png: %ld runs: %ld decoded identically, %ld rejected by both, %ld stricter (", iters, both_ok, both_err, strict);
  int first = 1;
  for (int c = 0; c < 64; c++) if (strict_by[c]) { printf("%scode %d: %ld", first ? "" : ", ", c, strict_by[c]); first = 0; }
  printf("), %ld over 64 MiB, %ld failures\n", large, bad);
  free(ws); free(dst);
  return bad != 0;
}

/* the zlib stream of a PNG's IDAT chunks */
static blob idat_of(const blob *f) {
  blob z = {malloc(f->n + 1), 0};
  for (size_t p = 8; p + 12 <= f->n;) {
    uint32_t len = be32(f->b + p);
    if (len > f->n - p - 12) break;
    if (memcmp(f->b + p + 4, "IDAT", 4) == 0) { memcpy(z.b + z.n, f->b + p + 8, len); z.n += len; }
    p += 12 + (size_t)len;
  }
  return z;
}

static int fuzz_zlib(long iters, const char *outdir, blob *fs, int nf) {
  int nz = nf + 8;
  blob *zs = calloc((size_t)nz, sizeof *zs);
  for (int i = 0; i < nf; i++) zs[i] = idat_of(&fs[i]);
  for (int i = nf; i < nz; i++) {           /* synthetic streams: levels, strategies, sizes */
    size_t n = 1000 + (size_t)(rnd() % 100000);
    uint8_t *in = malloc(n);
    for (size_t j = 0; j < n; j++) in[j] = j > 3 && rnd() % 3 ? in[j - 1 - rnd() % 3] : (uint8_t)(rnd() % (i % 2 ? 256 : 8));
    z_stream s; memset(&s, 0, sizeof s);
    deflateInit2(&s, (int)(rnd() % 10), Z_DEFLATED, 9 + (int)(rnd() % 7), 8, (int)(rnd() % 5));
    zs[i].b = malloc(compressBound(n) + 64);
    s.next_in = in; s.avail_in = (uInt)n; s.next_out = zs[i].b; s.avail_out = (uInt)(compressBound(n) + 64);
    deflate(&s, Z_FINISH); zs[i].n = s.total_out; deflateEnd(&s);
    free(in);
  }
  long both_ok = 0, both_err = 0, trailing = 0, bad = 0;
  size_t iwsz = clever_inflate_ws_size();
  uint8_t *iw = malloc(iwsz);
  size_t ocap = (size_t)80 << 20;
  uint8_t *a = malloc(ocap), *b = malloc(ocap);
  for (long it = 0; it < iters; it++) {
    blob *z = &zs[rnd() % (uint64_t)nz];
    if (z->n == 0) continue;
    size_t cap = z->n * 2 + 64;
    uint8_t *m = malloc(cap);
    memcpy(m, z->b, z->n);
    size_t n = z->n;
    int kinds = 1 + (int)(rnd() % 3);
    for (int k = 0; k < kinds; k++) {
      uint64_t op = rnd() % 6;
      size_t at = (size_t)(rnd() % n);
      if (op <= 2) m[at] ^= (uint8_t)(1u << (rnd() % 8));
      else if (op == 3) m[at] = (uint8_t)rnd();
      else if (op == 4 && n > 1) n = 1 + (size_t)(rnd() % (n - 1));
      else if (op == 5 && n + 8 < cap) { size_t k2 = 1 + (size_t)(rnd() % 8); memmove(m + at + k2, m + at, n - at); for (size_t j = 0; j < k2; j++) m[at + j] = (uint8_t)rnd(); n += k2; }
    }
    /* half the runs: the raw DEFLATE stream inside (no header, no Adler-32), against zlib's
     * raw inflate; a stream that ends before the input does is Clever's trailing-bytes rule */
    int raw = (int)(rnd() % 2);
    uLongf an = ocap;
    int zr;
    uint64_t cr;
    if (raw && n > 6) {
      /* without the 2-byte header and (usually) the 4-byte Adler-32 */
      size_t rn = rnd() % 4 ? n - 6 : n - 2;
      z_stream s; memset(&s, 0, sizeof s);
      inflateInit2(&s, -15);
      s.next_in = m + 2; s.avail_in = (uInt)rn; s.next_out = a; s.avail_out = (uInt)ocap;
      int q = inflate(&s, Z_FINISH);
      an = s.total_out;
      zr = q == Z_STREAM_END ? (s.avail_in == 0 ? Z_OK : 99) : Z_DATA_ERROR;
      inflateEnd(&s);
      cr = clever_deflate_decompress(b, ocap, m + 2, rn, iw, iwsz);
      if (zr == 99) {
        /* zlib ended early: Clever must reject the bytes after the end, having decoded the
         * same stream up to there */
        if (clever_png_is_error(cr) && clever_png_error_code(cr) == E_TRAILING) { trailing++; free(m); continue; }
        printf("FAIL raw: zlib ends before the input, clever %llu\n", (unsigned long long)(clever_png_is_error(cr) ? clever_png_error_code(cr) : cr));
        bad++; save(outdir, "RWRONG-trailing", m, n); free(m); continue;
      }
    } else {
      zr = uncompress(a, &an, m, (uLong)n);
      cr = clever_zlib_decompress(b, ocap, m, n, iw, iwsz);
    }
    int c_ok = !clever_png_is_error(cr);
    if (zr == Z_OK && c_ok) {
      if (cr != an || memcmp(a, b, an)) { printf("FAIL zlib: bytes differ\n"); bad++; save(outdir, "ZWRONG-bytes", m, n); } else both_ok++;
    } else if (zr != Z_OK && !c_ok) both_err++;
    else if (zr == Z_OK && clever_png_error_code(cr) == E_TRAILING) trailing++;
    else { printf("FAIL zlib: zlib %d, clever %s %llu\n", zr, c_ok ? "ok" : "error", (unsigned long long)(c_ok ? cr : clever_png_error_code(cr))); bad++; save(outdir, "ZWRONG", m, n); }
    free(m);
  }
  printf("zlib: %ld runs: %ld inflated identically, %ld rejected by both, %ld rejected by Clever for trailing bytes, %ld failures\n",
         iters, both_ok, both_err, trailing, bad);
  return bad != 0;
}

static int fuzz_enc(long iters, const char *outdir) {
  static const int cts[5] = {0, 2, 3, 4, 6};
  static const int depths[5][5] = {{1, 2, 4, 8, 16}, {8, 16, 0, 0, 0}, {1, 2, 4, 8, 0}, {8, 16, 0, 0, 0}, {8, 16, 0, 0, 0}};
  static const int nd[5] = {5, 2, 4, 2, 2};
  long ok = 0, bad = 0;
  for (long it = 0; it < iters; it++) {
    int ci = (int)(rnd() % 5), ct = cts[ci], d = depths[ci][rnd() % (uint64_t)nd[ci]];
    uint32_t w = 1 + (uint32_t)(rnd() % (rnd() % 8 == 0 ? 600 : 70)), h = 1 + (uint32_t)(rnd() % (rnd() % 8 == 0 ? 300 : 40));
    int ch = ct == 2 ? 3 : ct == 4 ? 2 : ct == 6 ? 4 : 1;
    size_t rb = ((size_t)w * ch * d + 7) / 8;
    uint8_t *px = malloc(rb * h + 1);
    int style = (int)(rnd() % 3);
    for (size_t i = 0; i < rb * h; i++) px[i] = style == 0 ? (uint8_t)rnd() : style == 1 ? (uint8_t)(i / 7 + (rnd() % 4)) : (uint8_t)((i / 13) % 5);
    uint8_t pal[1024];
    int npal = 0;
    if (ct == 3) {
      npal = 1 << d;
      for (int i = 0; i < npal * 4; i++) pal[i] = (uint8_t)rnd();
      if (rnd() % 2) for (int i = 0; i < npal; i++) pal[4 * i + 3] = 255;
    }
    /* the padding bits after a row's last pixel are 0 (they are not pixels) */
    if ((w * ch * d) % 8) for (uint32_t y = 0; y < h; y++) px[y * rb + rb - 1] &= (uint8_t)(0xFF00 >> ((w * ch * d) % 8));
    int level = (int)(rnd() % 10);
    uint64_t wsz = clever_png_encode_ws_size(w, h, (uint32_t)ct, (uint32_t)d), cap = clever_png_encode_bound(w, h, (uint32_t)ct, (uint32_t)d, (uint32_t)npal);
    uint8_t *ws = malloc(wsz), *out = malloc(cap);
    uint64_t r = clever_png_encode(out, cap, px, rb * h, w, h, (uint32_t)ct, (uint32_t)d, pal, (uint64_t)npal * 4, (uint32_t)level, ws, wsz);
    uint8_t *back = NULL;
    size_t bn = 0;
    int fail = clever_png_is_error(r) || libpng_decode(out, r, &back, &bn) != 0 || bn != rb * h || memcmp(back, px, bn) != 0;
    if (!fail) {
      uint64_t dsz = clever_png_decode_ws_size(out, r, 0);
      uint8_t *dws = malloc(dsz), *dec = malloc(rb * h + 1);
      fail = clever_png_decode(dec, rb * h, out, r, 0, dws, dsz) != rb * h || memcmp(dec, px, rb * h) != 0;
      free(dws); free(dec);
    }
    if (fail) { printf("FAIL enc: %ux%u ct %d depth %d level %d\n", w, h, ct, d, level); bad++; save(outdir, "EWRONG", px, rb * h); }
    else ok++;
    free(back); free(px); free(ws); free(out);
  }
  printf("enc: %ld random images encoded and decoded back by libpng and Clever, %ld failures\n", ok, bad);
  return bad != 0;
}

int main(int argc, char **argv) {
  if (argc < 5) { fprintf(stderr, "usage: dfuzz png|zlib|enc SEED ITERS OUTDIR [FILE.png...]\n"); return 2; }
  rs = strtoull(argv[2], 0, 10) * 0x9E3779B97F4A7C15ull + 1;
  long iters = atol(argv[3]);
  const char *outdir = argv[4];
  int nf = argc - 5;
  blob *fs = calloc((size_t)(nf > 0 ? nf : 1), sizeof *fs);
  for (int i = 0; i < nf; i++) {
    fs[i].b = slurp(argv[5 + i], &fs[i].n);
    if (!fs[i].b) { fprintf(stderr, "cannot read %s\n", argv[5 + i]); return 2; }
  }
  if (strcmp(argv[1], "png") == 0) return fuzz_png(iters, outdir, fs, nf);
  if (strcmp(argv[1], "zlib") == 0) return fuzz_zlib(iters, outdir, fs, nf);
  return fuzz_enc(iters, outdir);
}
