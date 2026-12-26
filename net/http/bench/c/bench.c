/* In-process benchmarks: Clever (out/dist/clever_http.c) against picohttpparser, llhttp 9.4.4 and
 * httparse 1.10.1 for HTTP/1.1, against nghttp2 1.71.0 and h2 0.4.20 for HPACK, on the same
 * buffers. bench/run.sh builds everything -O3 -mcpu=native (Rust: --release, target-cpu=native).
 *
 *   bench MODE ROUNDS MS FILE...
 *
 *   req      request heads (bench/corpus.py's req-*.http): every parser gives the method, the
 *            target, the version and the name and value spans of every field (64 field
 *            slots). Clever also checks and reports the framing (Content-Length,
 *            Transfer-Encoding, Host, Connection). llhttp gets the head through its
 *            callbacks (on_method, on_url, on_header_field, on_header_value recording spans)
 *            after llhttp_reset, and runs its own framing checks.
 *   resp     response heads (resp-*.http), the same way
 *   chunked  chunked bodies (chunked-*.bin) decoded to one contiguous buffer: Clever from src
 *            to dst; picohttpparser in place (phr_decode_chunked; each call first restores the
 *            input with memcpy, which is timed too: the "memcpy" column times that copy
 *            alone); llhttp after a parsed head (its parser state restored by a struct copy),
 *            on_body copying to dst; httparse: parse_chunk_size per chunk, the data copied,
 *            parse_headers for the trailers
 *   hpack-dec  an HTTP/2 session (hpack-*.txt, 64 header lists) encoded once by nghttp2's
 *            deflater; each call decodes every block with a fresh decoder (Clever's context
 *            initialized, nghttp2_hd_inflate_new/del, h2's Decoder::new), each field's name
 *            and value copied out (nghttp2 and h2 hand them out in their own buffers)
 *   hpack-enc  the same lists encoded with a fresh encoder per call; Huffman when shorter,
 *            nghttp2's indexing policy (Clever's flags 0); h2 encodes prepared Header values
 *            (cloned, as from a HeaderMap). The block sizes are printed.
 *
 * Every output is checked first (spans equal across parsers, decoded bytes equal). Then
 * ROUNDS rounds; in each the implementations take turns (the order rotates every round),
 * each running back to back for about MS milliseconds of thread CPU time (CLOCK_THREAD_
 * CPUTIME_ID, read once per batch of calls lasting at least 20 microseconds); its time is
 * the mean per call. Prints per workload the median MB/s of each (bytes of the head, of the
 * chunked body, of the header lists' names and values) and the medians of the per-round
 * ratios other / Clever time (above 1: Clever faster). */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/qos.h>
#include <time.h>
#include <nghttp2/nghttp2.h>
#include "../../tests/c/refs.h"

static double now(void) {
  struct timespec t;
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
  return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}
static int cmpd(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
static double median(double *v, int n) { qsort(v, (size_t)n, sizeof *v, cmpd); return n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2; }

static uint8_t *slurp(const char *p, size_t *n) {
  FILE *f = fopen(p, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  long len = ftell(f);
  fseek(f, 0, SEEK_SET);
  uint8_t *b = malloc(len > 0 ? (size_t)len + 64 : 64);
  if (len > 0 && fread(b, 1, (size_t)len, f) != (size_t)len) { fclose(f); free(b); return NULL; }
  fclose(f);
  *n = (size_t)len;
  return b;
}

/* ---- jobs ------------------------------------------------------------------------------- */

enum { MAXIMPL = 5 };
typedef struct {
  const uint8_t *src; size_t n;          /* the input */
  size_t bytes;                          /* the bytes a call counts for MB/s */
  uint8_t *dst; size_t cap;              /* output */
  uint8_t *work;                         /* picohttpparser's in-place copy */
  int response;
  /* HPACK */
  int nblocks;
  const uint8_t **blk; const size_t *blkn;   /* the session's blocks (nghttp2's) */
  const uint8_t **lsrc; const size_t *lsrcn; const uint32_t **lsp; const int *lcount;   /* the lists */
  void **prepared;                       /* h2's prepared lists */
  uint8_t *ctx; size_t ctxn;             /* Clever's context */
  size_t outbytes;                       /* encode: the blocks' total */
  llhttp_t llsaved;                      /* chunked: llhttp after the head */
} job_t;
typedef int (*impl_fn)(job_t *);

/* ---- heads ------------------------------------------------------------------------------ */

static uint32_t hd[4 * 64];
static int head_clever(job_t *j) {
  uint64_t info[16];
  uint64_t r = j->response ? clever_http_parse_response(j->src, j->n, info, 16, hd, 4 * 64)
                           : clever_http_parse_request(j->src, j->n, info, 16, hd, 4 * 64);
  return r != j->n;
}
static int head_pico(job_t *j) {
  struct phr_header h[64];
  size_t nh = 64; int minor, r;
  if (j->response) {
    int status; const char *msg; size_t ml;
    r = phr_parse_response((const char *)j->src, j->n, &minor, &status, &msg, &ml, h, &nh, 0);
  } else {
    const char *m, *p; size_t ml, pl;
    r = phr_parse_request((const char *)j->src, j->n, &m, &ml, &p, &pl, &minor, h, &nh, 0);
  }
  return r != (int)j->n;
}
static int head_httparse(job_t *j) {
  uint64_t info[6];
  int64_t r = j->response ? hp_parse_response(j->src, j->n, info, hd, 64) : hp_parse_request(j->src, j->n, info, hd, 64);
  return r != (int64_t)j->n;
}
static llhttp_settings_t lls;
static llhttp_t llp;
static msg_t llm;
static int head_llhttp(job_t *j) {
  ll_ctx c = {j->src, &llm, 0, 0, 64};
  llm.nh = 0; llm.ml = 0; llm.tl = 0;
  llhttp_init(&llp, j->response ? HTTP_RESPONSE : HTTP_REQUEST, &lls);
  llp.data = &c;
  llhttp_errno_t e = llhttp_execute(&llp, (const char *)j->src, j->n);
  return !(c.done && (e == HPE_OK || e == HPE_PAUSED_UPGRADE));
}

/* ---- chunked ---------------------------------------------------------------------------- */

static int ch_clever(job_t *j) {
  uint64_t st[8];
  clever_http_chunked_init(st, 8);
  uint64_t r = clever_http_chunked_decode(st, 8, j->src, j->n, j->dst, j->cap);
  return r != j->n || !st[3];
}
static int ch_pico(job_t *j) {
  struct phr_chunked_decoder dec;
  memset(&dec, 0, sizeof dec);
  dec.consume_trailer = 1;
  memcpy(j->work, j->src, j->n);
  size_t sz = j->n;
  ssize_t r = phr_decode_chunked(&dec, (char *)j->work, &sz);
  return r != 0;
}
static int ch_memcpy(job_t *j) {
  memcpy(j->work, j->src, j->n);
  __asm__ volatile("" ::"r"(j->work) : "memory");
  return 0;
}
typedef struct { uint8_t *out; size_t dn; int done; } chb;
static int chb_body(llhttp_t *p, const char *at, size_t len) {
  chb *c = p->data;
  memcpy(c->out + c->dn, at, len);
  c->dn += len;
  return 0;
}
static int chb_done(llhttp_t *p) { ((chb *)p->data)->done = 1; return HPE_PAUSED; }
static llhttp_settings_t chs;
static int ch_llhttp(job_t *j) {
  llhttp_t p = j->llsaved;
  chb c = {j->dst, 0, 0};
  p.data = &c;
  llhttp_errno_t e = llhttp_execute(&p, (const char *)j->src, j->n);
  return !(e == HPE_PAUSED && c.done);
}
static int ch_httparse(job_t *j) {
  uint64_t consumed;
  int64_t r = hp_chunked_decode(j->src, j->n, j->dst, j->cap, &consumed);
  return r < 0 || consumed != j->n;
}

/* ---- HPACK ------------------------------------------------------------------------------ */

typedef struct H2Dec H2Dec;
typedef struct H2Enc H2Enc;
H2Dec *h2_decoder_new(size_t size);
void h2_decoder_free(H2Dec *d);
int64_t h2_decode(H2Dec *d, const uint8_t *blk, size_t len, uint8_t *out, size_t cap, uint32_t *hdrs, size_t maxh);
H2Enc *h2_encoder_new(size_t size);
void h2_encoder_free(H2Enc *e);
void *h2_prepare(const uint8_t *src, size_t len, const uint32_t *hdrs, size_t count);
int64_t h2_encode(H2Enc *e, const void *p, uint8_t *out, size_t cap);

static uint32_t hsp[4 * 64];
static int dec_clever(job_t *j) {
  if (clever_hpack_init(j->ctx, j->ctxn, 4096)) return 1;
  for (int b = 0; b < j->nblocks; b++) {
    uint64_t r = clever_hpack_decode(j->ctx, j->ctxn, j->blk[b], j->blkn[b], j->dst, j->cap, hsp, 4 * 64, 0);
    if (r != (uint64_t)j->lcount[b]) return 1;
  }
  return 0;
}
static int dec_nghttp2(job_t *j) {
  nghttp2_hd_inflater *inf;
  if (nghttp2_hd_inflate_new(&inf)) return 1;
  int bad = 0;
  for (int b = 0; b < j->nblocks && !bad; b++) {
    const uint8_t *in = j->blk[b]; size_t n = j->blkn[b];
    size_t o = 0; int i = 0;
    for (;;) {
      nghttp2_nv nv; int fl = 0;
      nghttp2_ssize rv = nghttp2_hd_inflate_hd3(inf, &nv, &fl, in, n, 1);
      if (rv < 0) { bad = 1; break; }
      in += rv; n -= (size_t)rv;
      if (fl & NGHTTP2_HD_INFLATE_EMIT) {
        hsp[4 * i] = (uint32_t)o; hsp[4 * i + 1] = (uint32_t)nv.namelen; memcpy(j->dst + o, nv.name, nv.namelen); o += nv.namelen;
        hsp[4 * i + 2] = (uint32_t)o; hsp[4 * i + 3] = (uint32_t)nv.valuelen; memcpy(j->dst + o, nv.value, nv.valuelen); o += nv.valuelen;
        i++;
      }
      if (fl & NGHTTP2_HD_INFLATE_FINAL) { nghttp2_hd_inflate_end_headers(inf); break; }
    }
    if (i != j->lcount[b]) bad = 1;
  }
  nghttp2_hd_inflate_del(inf);
  return bad;
}
static int dec_h2(job_t *j) {
  H2Dec *d = h2_decoder_new(4096);
  int bad = 0;
  for (int b = 0; b < j->nblocks && !bad; b++)
    if (h2_decode(d, j->blk[b], j->blkn[b], j->dst, j->cap, hsp, 64) != j->lcount[b]) bad = 1;
  h2_decoder_free(d);
  return bad;
}
static int enc_clever(job_t *j) {
  if (clever_hpack_init(j->ctx, j->ctxn, 4096)) return 1;
  size_t tot = 0;
  for (int b = 0; b < j->nblocks; b++) {
    uint64_t r = clever_hpack_encode(j->ctx, j->ctxn, j->lsrc[b], j->lsrcn[b], j->lsp[b], 4 * (uint64_t)j->lcount[b],
                                     (uint64_t)j->lcount[b], j->dst, j->cap, 0);
    if (clever_http_is_error(r)) return 1;
    tot += (size_t)r;
  }
  j->outbytes = tot;
  return 0;
}
static int enc_nghttp2(job_t *j) {
  nghttp2_hd_deflater *def;
  if (nghttp2_hd_deflate_new(&def, 4096)) return 1;
  size_t tot = 0;
  int bad = 0;
  nghttp2_nv nv[64];
  for (int b = 0; b < j->nblocks && !bad; b++) {
    const uint32_t *sp = j->lsp[b];
    for (int i = 0; i < j->lcount[b]; i++) {
      nv[i].name = (uint8_t *)j->lsrc[b] + sp[4 * i]; nv[i].namelen = sp[4 * i + 1];
      nv[i].value = (uint8_t *)j->lsrc[b] + sp[4 * i + 2]; nv[i].valuelen = sp[4 * i + 3];
      nv[i].flags = NGHTTP2_NV_FLAG_NONE;
    }
    nghttp2_ssize r = nghttp2_hd_deflate_hd2(def, j->dst, j->cap, nv, (size_t)j->lcount[b]);
    if (r < 0) bad = 1; else tot += (size_t)r;
  }
  nghttp2_hd_deflate_del(def);
  j->outbytes = tot;
  return bad;
}
static int enc_h2(job_t *j) {
  H2Enc *e = h2_encoder_new(4096);
  size_t tot = 0;
  int bad = 0;
  for (int b = 0; b < j->nblocks && !bad; b++) {
    int64_t r = h2_encode(e, j->prepared[b], j->dst, j->cap);
    if (r < 0) bad = 1; else tot += (size_t)r;
  }
  h2_encoder_free(e);
  j->outbytes = tot;
  return bad;
}

/* ---- the timing loop -------------------------------------------------------------------- */

static int rounds;
static double ms;

static void run(const char *what, const char *file, job_t *j, impl_fn *impls, const char **names, int k, const char *extra) {
  for (int i = 0; i < k; i++)
    if (impls[i](j)) { printf("%-24s %-24s %s: FAILED (check)\n", what, file, names[i]); return; }
  /* calls are timed in batches of at least 20 microseconds: reading the thread CPU clock
   * costs as much as parsing a small head */
  long batch[MAXIMPL];
  for (int i = 0; i < k; i++) {
    batch[i] = 1;
    for (;;) {
      double t0 = now();
      for (long c = 0; c < batch[i]; c++) impls[i](j);
      if ((now() - t0) * 1e6 >= 20 || batch[i] >= (1L << 24)) break;
      batch[i] *= 2;
    }
  }
  double t[MAXIMPL][64], ratio[MAXIMPL][64];
  for (int rd = 0; rd < rounds; rd++) {
    double per[MAXIMPL];
    for (int s = 0; s < k; s++) {
      int i = (s + rd) % k;
      long calls = 0;
      double t0 = now(), t1;
      do {
        for (long c = 0; c < batch[i]; c++) impls[i](j);
        calls += batch[i];
        t1 = now();
      } while ((t1 - t0) * 1e3 < ms);
      per[i] = (t1 - t0) / (double)calls;
    }
    for (int i = 0; i < k; i++) { t[i][rd] = (double)j->bytes / per[i] / 1e6; ratio[i][rd] = per[i] / per[0]; }
  }
  double ns0 = 0;
  printf("%-24s %-24s", what, file);
  for (int i = 0; i < k; i++) {
    double mb = median(t[i], rounds);
    if (i == 0) ns0 = (double)j->bytes / mb * 1e3;
    printf("  %s %7.0f", names[i], mb);
  }
  printf("  MB/s (clever %.1f ns/call) |", ns0);
  for (int i = 1; i < k; i++) printf(" %s/clever %.3f", names[i], median(ratio[i], rounds));
  printf("%s\n", extra ? extra : "");
  fflush(stdout);
}

/* the header lists of an hpack-*.txt file */
static int load_lists(const char *path, uint8_t **src, size_t *srcn, uint32_t **sp, int *count, size_t *total) {
  FILE *f = fopen(path, "r");
  if (!f) return -1;
  char line[4096];
  int nl = 0;
  src[0] = malloc(1 << 14); sp[0] = malloc(4 * 64 * sizeof(uint32_t)); srcn[0] = 0; count[0] = 0;
  *total = 0;
  while (fgets(line, sizeof line, f)) {
    line[strcspn(line, "\n")] = 0;
    if (!line[0]) {
      nl++;
      src[nl] = malloc(1 << 14); sp[nl] = malloc(4 * 64 * sizeof(uint32_t)); srcn[nl] = 0; count[nl] = 0;
      continue;
    }
    char *tab = strchr(line, '\t');
    *tab = 0;
    size_t a = strlen(line), b = strlen(tab + 1);
    int i = count[nl]++;
    sp[nl][4 * i] = (uint32_t)srcn[nl]; sp[nl][4 * i + 1] = (uint32_t)a; memcpy(src[nl] + srcn[nl], line, a); srcn[nl] += a;
    sp[nl][4 * i + 2] = (uint32_t)srcn[nl]; sp[nl][4 * i + 3] = (uint32_t)b; memcpy(src[nl] + srcn[nl], tab + 1, b); srcn[nl] += b;
    *total += a + b;
  }
  fclose(f);
  return nl;
}

int main(int argc, char **argv) {
  if (argc < 5) { fprintf(stderr, "usage: bench req|resp|chunked|hpack-dec|hpack-enc ROUNDS MS FILE...\n"); return 2; }
  pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
  const char *mode = argv[1];
  rounds = atoi(argv[2]);
  if (rounds > 64) rounds = 64;
  ms = atof(argv[3]);
  ll_settings_init(&lls);
  llhttp_settings_init(&chs);
  chs.on_body = chb_body;
  chs.on_message_complete = chb_done;
  for (int a = 4; a < argc; a++) {
    size_t n;
    uint8_t *src = slurp(argv[a], &n);
    if (!src) { fprintf(stderr, "cannot read %s\n", argv[a]); return 2; }
    const char *file = strrchr(argv[a], '/') ? strrchr(argv[a], '/') + 1 : argv[a];
    job_t j;
    memset(&j, 0, sizeof j);
    j.src = src; j.n = n; j.bytes = n;
    j.cap = 1 << 20; j.dst = malloc(j.cap); j.work = malloc(n + 64);
    if (!strcmp(mode, "req") || !strcmp(mode, "resp")) {
      j.response = !strcmp(mode, "resp");
      /* the parsers agree on the head first */
      msg_t c, p, h, l;
      clever_msg(src, n, j.response, 64, &c); pico_msg(src, n, j.response, 64, &p);
      httparse_msg(src, n, j.response, 64, &h); llhttp_msg(src, n, j.response, 64, &l);
      if (c.verdict != V_OK || p.verdict != V_OK || h.verdict != V_OK || l.verdict != V_OK || c.head != n || p.head != n ||
          h.head != n || l.head != n || c.nh != p.nh || c.nh != h.nh || c.nh != l.nh)
        printf("%s: the parsers disagree on the head\n", file);
      impl_fn impls[] = {head_clever, head_pico, head_httparse, head_llhttp};
      const char *names[] = {"clever", "pico", "httparse", "llhttp"};
      char extra[64];
      snprintf(extra, sizeof extra, "  (%zu bytes, %d fields)", n, c.nh);
      run(j.response ? "response head" : "request head", file, &j, impls, names, 4, extra);
    } else if (!strcmp(mode, "chunked")) {
      static const char head[] = "POST / HTTP/1.1\r\nHost: a\r\nTransfer-Encoding: chunked\r\n\r\n";
      llhttp_init(&j.llsaved, HTTP_REQUEST, &chs);
      if (llhttp_execute(&j.llsaved, head, sizeof head - 1) != HPE_OK) printf("llhttp: head\n");
      /* the decoders agree */
      static uint8_t a1[1 << 17], a2[1 << 17];
      uint64_t st[8]; clever_http_chunked_init(st, 8);
      clever_http_chunked_decode(st, 8, src, n, a1, sizeof a1);
      size_t dn = st[2];
      uint64_t consumed; int64_t hr = hp_chunked_decode(src, n, a2, sizeof a2, &consumed);
      if (hr != (int64_t)dn || memcmp(a1, a2, dn)) printf("%s: Clever and httparse decode differently\n", file);
      impl_fn impls[] = {ch_clever, ch_pico, ch_llhttp, ch_httparse, ch_memcpy};
      const char *names[] = {"clever", "pico", "llhttp", "httparse", "memcpy"};
      char extra[64];
      snprintf(extra, sizeof extra, "  (%zu bytes to %zu)", n, dn);
      run("chunked body", file, &j, impls, names, 5, extra);
    } else if (!strcmp(mode, "hpack-dec") || !strcmp(mode, "hpack-enc")) {
      static uint8_t *ls[256]; static size_t lsn[256]; static uint32_t *lsp[256]; static int lc[256];
      size_t total;
      int nb = load_lists(argv[a], ls, lsn, lsp, lc, &total);
      if (nb <= 0) { fprintf(stderr, "no lists in %s\n", argv[a]); return 2; }
      j.nblocks = nb; j.lsrc = (const uint8_t **)ls; j.lsrcn = lsn; j.lsp = (const uint32_t **)lsp; j.lcount = lc;
      j.bytes = total;
      j.ctxn = clever_hpack_ctx_size(4096); j.ctx = malloc(j.ctxn);
      if (!strcmp(mode, "hpack-dec")) {
        /* the session as nghttp2's deflater encodes it */
        static uint8_t *blk[256]; static size_t blkn[256];
        nghttp2_hd_deflater *def; nghttp2_hd_deflate_new(&def, 4096);
        size_t enc = 0;
        for (int b = 0; b < nb; b++) {
          nghttp2_nv nv[64];
          for (int i = 0; i < lc[b]; i++) {
            nv[i].name = ls[b] + lsp[b][4 * i]; nv[i].namelen = lsp[b][4 * i + 1];
            nv[i].value = ls[b] + lsp[b][4 * i + 2]; nv[i].valuelen = lsp[b][4 * i + 3]; nv[i].flags = 0;
          }
          blk[b] = malloc(1 << 14);
          blkn[b] = (size_t)nghttp2_hd_deflate_hd2(def, blk[b], 1 << 14, nv, (size_t)lc[b]);
          enc += blkn[b];
        }
        nghttp2_hd_deflate_del(def);
        j.blk = (const uint8_t **)blk; j.blkn = blkn;
        impl_fn impls[] = {dec_clever, dec_nghttp2, dec_h2};
        const char *names[] = {"clever", "nghttp2", "h2"};
        char extra[96];
        snprintf(extra, sizeof extra, "  (%d blocks, %zu bytes encoded, %zu decoded)", nb, enc, total);
        run("hpack decode", file, &j, impls, names, 3, extra);
      } else {
        static void *prep[256];
        for (int b = 0; b < nb; b++) prep[b] = h2_prepare(ls[b], lsn[b], lsp[b], (size_t)lc[b]);
        j.prepared = prep;
        size_t sz[3];
        enc_clever(&j); sz[0] = j.outbytes; enc_nghttp2(&j); sz[1] = j.outbytes; enc_h2(&j); sz[2] = j.outbytes;
        impl_fn impls[] = {enc_clever, enc_nghttp2, enc_h2};
        const char *names[] = {"clever", "nghttp2", "h2"};
        char extra[128];
        snprintf(extra, sizeof extra, "  (%d lists, %zu bytes; blocks: clever %zu, nghttp2 %zu, h2 %zu)", nb, total, sz[0], sz[1], sz[2]);
        run("hpack encode", file, &j, impls, names, 3, extra);
      }
    }
  }
  return 0;
}
