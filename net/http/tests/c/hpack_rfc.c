/* RFC 7541 Appendix C (C.2 .. C.6) against clever-http's HPACK, from
 * tests/vectors/rfc7541_c.txt (tests/rfc_vectors.py extracts it from the RFC's text):
 *
 *  - decoding every block gives the RFC's header list, in order, and the RFC's dynamic table
 *    size after it (a sequence shares one decoder, as one connection does);
 *  - encoding the RFC's header list with the RFC's choices (the flags of the `seq` line)
 *    gives the RFC's bytes exactly, and the table size after it;
 *  - with nghttp2 linked (-DWITH_NGHTTP2), nghttp2's inflater decodes Clever's blocks to the
 *    same lists, and Clever decodes the blocks nghttp2's deflater makes.
 *
 *   hpack_rfc FILE          exit 0 when every check passes
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "clever_http.h"
#ifdef WITH_NGHTTP2
#include <nghttp2/nghttp2.h>
#endif

enum { MAXF = 16, CAP = 1 << 16 };
typedef struct { char name[128], value[128]; int never; } field_t;

static int fails = 0, checks = 0;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static size_t unhex(const char *h, uint8_t *out) {
  size_t n = 0;
  for (; h[0] && h[1]; h += 2) { unsigned x; sscanf(h, "%2x", &x); out[n++] = (uint8_t)x; }
  return n;
}

static uint8_t *dctx, *ectx;
static uint64_t ctxlen;

/* decodes blk with Clever and compares with the expected list */
static void check_decode(const char *name, const uint8_t *blk, size_t n, field_t *f, int nf, uint64_t size) {
  static uint8_t out[CAP];
  uint32_t hd[4 * 64];
  uint64_t r = clever_hpack_decode(dctx, ctxlen, blk, n, out, sizeof out, hd, 4 * 64, 1);
  CHECK(!clever_http_is_error(r) && r == (uint64_t)nf, "%s: decode gives %llu fields (code %llu), want %d", name,
        (unsigned long long)r, (unsigned long long)clever_http_error_code(r), nf);
  if (r != (uint64_t)nf) return;
  for (int i = 0; i < nf; i++) {
    uint32_t nl = hd[4 * i + 1] & 0x7FFFFFFFu, vl = hd[4 * i + 3];
    int never = (hd[4 * i + 1] >> 31) & 1;
    CHECK(nl == strlen(f[i].name) && !memcmp(out + hd[4 * i], f[i].name, nl) && vl == strlen(f[i].value) &&
          !memcmp(out + hd[4 * i + 2], f[i].value, vl) && never == f[i].never,
          "%s: field %d decodes to %.*s: %.*s (never %d)", name, i, (int)nl, out + hd[4 * i], (int)vl, out + hd[4 * i + 2], never);
  }
  CHECK(clever_hpack_table_size(dctx, ctxlen) == size, "%s: decoder table size %llu, want %llu", name,
        (unsigned long long)clever_hpack_table_size(dctx, ctxlen), (unsigned long long)size);
}

#ifdef WITH_NGHTTP2
static nghttp2_hd_inflater *ninf;
static nghttp2_hd_deflater *ndef;
/* nghttp2 decodes blk: the same list */
static void check_nghttp2_decodes(const char *name, const uint8_t *blk0, size_t n0, field_t *f, int nf, uint64_t update) {
  /* a table smaller than the default 4096 is announced in the block, as SETTINGS would */
  static uint8_t tmp[CAP];
  size_t n = 0;
  if (update) {
    uint64_t v = update - 31;
    tmp[n++] = 0x3f;
    while (v >= 128) { tmp[n++] = (uint8_t)(v | 128); v >>= 7; }
    tmp[n++] = (uint8_t)v;
  }
  memcpy(tmp + n, blk0, n0);
  n += n0;
  const uint8_t *blk = tmp;
  int i = 0, ok = 1;
  for (;;) {
    nghttp2_nv nv; int fl = 0;
    nghttp2_ssize rv = nghttp2_hd_inflate_hd3(ninf, &nv, &fl, blk, n, 1);
    if (rv < 0) { ok = 0; break; }
    blk += rv; n -= (size_t)rv;
    if (fl & NGHTTP2_HD_INFLATE_EMIT) {
      if (i >= nf || nv.namelen != strlen(f[i].name) || memcmp(nv.name, f[i].name, nv.namelen) ||
          nv.valuelen != strlen(f[i].value) || memcmp(nv.value, f[i].value, nv.valuelen)) ok = 0;
      i++;
    }
    if (fl & NGHTTP2_HD_INFLATE_FINAL) { nghttp2_hd_inflate_end_headers(ninf); break; }
    if (rv == 0 && n == 0) break;
  }
  CHECK(ok && i == nf, "%s: nghttp2 does not decode Clever's block to the list", name);
}
#endif

static void run_seq(const char *seqname, uint64_t table, uint64_t flags, FILE *in) {
  char line[4096];
  CHECK(clever_hpack_init(dctx, ctxlen, table) == 0, "%s: init", seqname);
  CHECK(clever_hpack_init(ectx, ctxlen, table) == 0, "%s: init", seqname);
#ifdef WITH_NGHTTP2
  nghttp2_hd_inflate_new(&ninf);
  int first = 1;
  nghttp2_hd_deflate_new(&ndef, table);
  uint8_t *dctx2 = malloc(ctxlen);
  clever_hpack_init(dctx2, ctxlen, table);
#endif
  char bname[64] = "";
  field_t f[MAXF]; int nf = 0;
  static uint8_t want[CAP], got[CAP], buf[CAP];
  size_t wn = 0; uint64_t size = 0;
  while (fgets(line, sizeof line, in)) {
    line[strcspn(line, "\n")] = 0;
    if (!strncmp(line, "block ", 6)) { snprintf(bname, sizeof bname, "%s", line + 6); nf = 0; }
    else if (!strncmp(line, "field ", 6)) {
      char *tab = strchr(line + 6, '\t');
      *tab = 0;
      snprintf(f[nf].name, sizeof f[nf].name, "%s", line + 6);
      snprintf(f[nf].value, sizeof f[nf].value, "%s", tab + 1);
      f[nf].never = 0;
      nf++;
    } else if (!strcmp(line, "never")) f[nf - 1].never = 1;
    else if (!strncmp(line, "hex ", 4)) wn = unhex(line + 4, want);
    else if (!strncmp(line, "size ", 5)) size = strtoull(line + 5, 0, 10);
    else if (!strcmp(line, "end")) {
      check_decode(bname, want, wn, f, nf, size);
      /* the encoder: the RFC's bytes */
      size_t sl = 0; uint32_t sp[4 * MAXF];
      for (int i = 0; i < nf; i++) {
        size_t a = strlen(f[i].name), b = strlen(f[i].value);
        sp[4 * i] = (uint32_t)sl; sp[4 * i + 1] = (uint32_t)a | (f[i].never ? 0x80000000u : 0); memcpy(buf + sl, f[i].name, a); sl += a;
        sp[4 * i + 2] = (uint32_t)sl; sp[4 * i + 3] = (uint32_t)b; memcpy(buf + sl, f[i].value, b); sl += b;
      }
      uint64_t r = clever_hpack_encode(ectx, ctxlen, buf, sl, sp, 4 * (uint64_t)nf, (uint64_t)nf, got, sizeof got, flags);
      CHECK(!clever_http_is_error(r) && r == wn && !memcmp(got, want, wn), "%s: encoding differs from the RFC's (%llu bytes, want %zu)",
            bname, (unsigned long long)r, wn);
      if (clever_http_is_error(r) || r != wn || memcmp(got, want, wn)) {
        printf("  got  "); for (uint64_t i = 0; i < r && i < 200; i++) printf("%02x", got[i]); printf("\n");
        printf("  want "); for (size_t i = 0; i < wn; i++) printf("%02x", want[i]); printf("\n");
      }
      CHECK(clever_hpack_table_size(ectx, ctxlen) == size, "%s: encoder table size %llu, want %llu", bname,
            (unsigned long long)clever_hpack_table_size(ectx, ctxlen), (unsigned long long)size);
#ifdef WITH_NGHTTP2
      check_nghttp2_decodes(bname, got, (size_t)r, f, nf, first && table != 4096 ? table : 0);
      first = 0;
      /* Clever decodes nghttp2's encoding of the list */
      nghttp2_nv nv[MAXF];
      for (int i = 0; i < nf; i++) {
        nv[i].name = (uint8_t *)f[i].name; nv[i].namelen = strlen(f[i].name);
        nv[i].value = (uint8_t *)f[i].value; nv[i].valuelen = strlen(f[i].value);
        nv[i].flags = f[i].never ? NGHTTP2_NV_FLAG_NO_INDEX : 0;
      }
      nghttp2_ssize m = nghttp2_hd_deflate_hd2(ndef, buf, sizeof buf, nv, (size_t)nf);
      static uint8_t out[CAP]; uint32_t hd[4 * 64];
      uint64_t d = clever_hpack_decode(dctx2, ctxlen, buf, (uint64_t)m, out, sizeof out, hd, 4 * 64, 1);
      int same = d == (uint64_t)nf;
      for (int i = 0; same && i < nf; i++)
        same = (hd[4 * i + 1] & 0x7FFFFFFFu) == nv[i].namelen && !memcmp(out + hd[4 * i], nv[i].name, nv[i].namelen) &&
               hd[4 * i + 3] == nv[i].valuelen && !memcmp(out + hd[4 * i + 2], nv[i].value, nv[i].valuelen);
      CHECK(m > 0 && same, "%s: Clever does not decode nghttp2's block to the list", bname);
#endif
    } else if (!strncmp(line, "seq ", 4) || line[0] == 0) {
      /* the next sequence: put the line back */
      fseek(in, -(long)strlen(line) - 1, SEEK_CUR);
      break;
    }
  }
#ifdef WITH_NGHTTP2
  nghttp2_hd_inflate_del(ninf);
  nghttp2_hd_deflate_del(ndef);
  free(dctx2);
#endif
}

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: hpack_rfc FILE\n"); return 2; }
  FILE *in = fopen(argv[1], "r");
  if (!in) { perror(argv[1]); return 2; }
  ctxlen = clever_hpack_ctx_size(4096);
  dctx = malloc(ctxlen); ectx = malloc(ctxlen);
  char line[256];
  int seqs = 0;
  while (fgets(line, sizeof line, in)) {
    char name[64]; unsigned long long table, flags;
    if (sscanf(line, "seq %63s %llu %llu", name, &table, &flags) == 3) { run_seq(name, table, flags, in); seqs++; }
  }
  printf("hpack RFC 7541 Appendix C: %d sequences, %d checks, %d failed\n", seqs, checks, fails);
  return fails != 0;
}
