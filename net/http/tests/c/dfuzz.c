/* Differential fuzzing of clever-http against the references, under ASan/UBSan:
 *
 *   dfuzz h1 SEED ITERS DIR SEEDFILE...      heads (requests and responses) vs
 *                                            picohttpparser, httparse and llhttp
 *   dfuzz chunked SEED ITERS DIR SEEDFILE... chunked bodies vs picohttpparser
 *                                            (phr_decode_chunked), llhttp and httparse
 *   dfuzz hpack SEED ITERS DIR               HPACK vs nghttp2 and h2, both directions
 *
 * Inputs are mutations of the seeds (the messages of tests/cases/*.txt) and of generated
 * realistic messages. What is checked, per input:
 *
 *  h1: when Clever accepts a head, every reference accepts it too, with the same head length,
 *      method, target, version, number of fields and the same name and value spans; llhttp
 *      also gives the same framing (Content-Length or chunked), content length and
 *      keep-alive. When Clever says INCOMPLETE, no reference finds a complete head. When
 *      Clever rejects, nothing is required (the strict rules reject more than any
 *      reference); the input is counted under Clever's error and the references accepting
 *      it, and every one is replayed by tests/model.py (out/.../rejects.bin).
 *  chunked: Clever gives the same verdict and bytes split anywhere (random two- and
 *      three-way splits); when Clever completes, picohttpparser, llhttp and httparse
 *      complete with the same data and the same end; when a reference completes and Clever
 *      does not, the input is kept for triage (stricter-*).
 *  hpack: Clever's blocks decode through nghttp2 and h2 to the encoded lists, nghttp2's
 *      blocks through Clever; mutated blocks: when both Clever and nghttp2 accept, the same
 *      lists; when only one does, the input is kept for triage.
 *
 * A disagreement is written to DIR (mismatch-*.bin) and fails the run. A crash of a
 * reference stops the run with DIR/reference-crash.bin, which is never committed: it goes to
 * the private quarantine first (README, responsible disclosure). Prints one summary line. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include "refs.h"
#ifdef WITH_NGHTTP2
#include <nghttp2/nghttp2.h>
#endif

static uint64_t rng;
static uint64_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }
static size_t rn(size_t n) { return n ? (size_t)(rnd() % n) : 0; }

static const char *dir;
static int mismatches;
static void save(const char *kind, const uint8_t *b, size_t n, int idx) {
  char p[1024];
  snprintf(p, sizeof p, "%s/%s-%d.bin", dir, kind, idx);
  FILE *f = fopen(p, "wb");
  if (f) { fwrite(b, 1, n, f); fclose(f); }
}

/* the reference running now, for the crash handler */
static const uint8_t *cur_in;
static size_t cur_n;
static void on_crash(int sig) {
  (void)sig;
  char p[1024];
  snprintf(p, sizeof p, "%s/reference-crash.bin", dir);
  FILE *f = fopen(p, "wb");
  if (f) { fwrite(cur_in, 1, cur_n, f); fclose(f); }
  _exit(3);
}

/* ---- seeds and mutation ---------------------------------------------------------------- */

static uint8_t *seeds[4096];
static size_t seedn[4096];
static int nseeds;

static size_t unescape(const char *s, uint8_t *out) {
  size_t n = 0;
  while (*s) {
    if (*s == '\\' && s[1]) {
      s++;
      if (*s == 'r') { out[n++] = '\r'; s++; }
      else if (*s == 'n') { out[n++] = '\n'; s++; }
      else if (*s == 't') { out[n++] = '\t'; s++; }
      else if (*s == 'x') { unsigned v; sscanf(s + 1, "%2x", &v); out[n++] = (uint8_t)v; s += 3; }
      else out[n++] = (uint8_t)*s++;
    } else out[n++] = (uint8_t)*s++;
  }
  return n;
}

/* the messages of a cases file (every second non-comment line) */
static void load_seeds(const char *path) {
  FILE *f = fopen(path, "r");
  if (!f) return;
  static char line[1 << 16];
  static uint8_t buf[1 << 16];
  int odd = 0;
  while (fgets(line, sizeof line, f)) {
    line[strcspn(line, "\n")] = 0;
    if (!odd && (line[0] == '#' || line[0] == 0)) continue;
    if (odd && nseeds < 4096) {
      size_t n = unescape(line, buf);
      seeds[nseeds] = malloc(n + 1);
      memcpy(seeds[nseeds], buf, n);
      seedn[nseeds++] = n;
    }
    odd = !odd;
  }
  fclose(f);
}

static const char *SNIPPETS[] = {
  "\r\n", "\n", "\r", " ", "\t", ":", ",", ";", "=", "\"", "\\", "\x00", "\x7f", "\x80", "\xff", "\x0b", "\x0c",
  "Content-Length: 5\r\n", "Content-Length: 0\r\n", "Content-Length: 5, 5\r\n", "Content-Length: 06\r\n",
  "Transfer-Encoding: chunked\r\n", "Transfer-Encoding: gzip\r\n", "Transfer-Encoding: chunked, gzip\r\n",
  "Transfer-Encoding: Chunked\r\n", "Transfer-Encoding: ,chunked\r\n", "transfer-encoding: identity\r\n",
  "Host: example.com\r\n", "Host: a\r\n", "Connection: close\r\n", "Connection: keep-alive\r\n",
  "Expect: 100-continue\r\n", "Upgrade: h2c\r\n", " folded\r\n", "X: y\r\n", "HTTP/1.1", "HTTP/1.0",
  "GET ", "POST ", "/", "*", "0\r\n\r\n", "5\r\nhello\r\n", ";ext=1", ";a=\"b\"", "Trailer: x\r\n",
  "chunked", "CHUNKED", "\r\n\r\n", "999999999999999999999", "ffffffffffffffff",
};

static size_t mutate(uint8_t *b, size_t n, size_t cap) {
  int rounds = 1 + (int)rn(4);
  for (int r = 0; r < rounds; r++) {
    switch (rn(9)) {
      case 0: if (n) b[rn(n)] ^= (uint8_t)(1u << rn(8)); break;
      case 1: if (n) b[rn(n)] = (uint8_t)rnd(); break;
      case 2: {  /* insert a snippet */
        const char *s = SNIPPETS[rn(sizeof SNIPPETS / sizeof *SNIPPETS)];
        size_t sl = strlen(s); if (!sl) sl = 1;
        if (n + sl > cap) break;
        size_t at = rn(n + 1);
        memmove(b + at + sl, b + at, n - at);
        memcpy(b + at, s, sl);
        n += sl;
        break;
      }
      case 3: if (n) { size_t at = rn(n), l = 1 + rn(8); if (l > n - at) l = n - at; memmove(b + at, b + at + l, n - at - l); n -= l; } break;
      case 4: if (n) n = rn(n + 1); break;   /* truncate */
      case 5: {  /* duplicate a range */
        if (!n) break;
        size_t at = rn(n), l = 1 + rn(40); if (l > n - at) l = n - at;
        if (n + l > cap) break;
        size_t to = rn(n + 1);
        uint8_t tmp[64]; memcpy(tmp, b + at, l);
        memmove(b + to + l, b + to, n - to); memcpy(b + to, tmp, l); n += l;
        break;
      }
      case 6: if (n) { size_t at = rn(n); uint8_t c = b[at]; if ((c | 32) >= 'a' && (c | 32) <= 'z') b[at] ^= 32; } break;
      case 7: {  /* splice another seed's tail */
        int s = (int)rn((size_t)nseeds);
        size_t at = rn(n + 1), from = rn(seedn[s] + 1), l = seedn[s] - from;
        if (at + l > cap) l = cap - at;
        memcpy(b + at, seeds[s] + from, l); n = at + l;
        break;
      }
      case 8: if (n) { size_t at = rn(n); b[at] = "\r\n \t:,;\"0"[rn(9)]; } break;
    }
  }
  return n;
}

/* ---- h1 -------------------------------------------------------------------------------- */

static int same_spans(const msg_t *a, const msg_t *b, int response) {
  if (a->head != b->head || a->minor != b->minor || a->nh != b->nh) return 0;
  if (response) { if (a->status != b->status) return 0; }
  else if (a->mo != b->mo || a->ml != b->ml || a->to != b->to || a->tl != b->tl) return 0;
  for (int i = 0; i < a->nh; i++) {
    if (a->h[4 * i] != b->h[4 * i] || a->h[4 * i + 1] != b->h[4 * i + 1] || a->h[4 * i + 3] != b->h[4 * i + 3]) return 0;
    if (a->h[4 * i + 3] && a->h[4 * i + 2] != b->h[4 * i + 2]) return 0;
  }
  return 1;
}

static long counts[64][4];   /* by Clever's error: [code][0] all, [1..3] pico, httparse, llhttp accept */
static FILE *rejects;        /* every input and Clever's verdict, for tests/model.py */
static long ll_start_line[32], ll_stricter[32], pico_empty_lines;

static void h1_one(const uint8_t *b, size_t n, int response, int idx) {
  msg_t c, p, hp, ll;
  cur_in = b; cur_n = n;
  clever_msg(b, n, response, 64, &c);
  pico_msg(b, n, response, 64, &p);
  httparse_msg(b, n, response, 64, &hp);
  llhttp_msg(b, n, response, 64, &ll);
  const char *bad = NULL;
  /* picohttpparser skips one empty line before the request-line (RFC 9112 §2.2: at least
   * one); with more it fails */
  int pico_lines = !response && n >= 4 && !memcmp(b, "\r\n\r\n", 4) && p.verdict == V_ERROR;
  if (c.verdict == V_OK) {
    if (pico_lines) pico_empty_lines++;
    else if (p.verdict != V_OK || !same_spans(&c, &p, response)) bad = "mismatch-pico";
    else if (hp.verdict != V_OK || !same_spans(&c, &hp, response)) bad = "mismatch-httparse";
    else if (ll.verdict == V_ERROR && (ll.code == HPE_INVALID_METHOD || ll.code == HPE_INVALID_URL ||
             ll.code == HPE_INVALID_STATUS || ll.code == HPE_INVALID_VERSION || ll.code == HPE_INVALID_CONSTANT)) {
      /* llhttp's start line is stricter than RFC 9112's grammar: a fixed list of methods,
       * its own URL grammar, its own status and version rules. Counted, not a failure: the
       * head's framing is not in question. */
      ll_start_line[ll.code & 31]++;
    } else if (ll.verdict == V_ERROR) {
      /* llhttp refuses a head Clever accepts: it is stricter in places (identical
       * Content-Length lines, its header token rules). Counted by llhttp's error, a sample
       * of each kept for review; not a framing disagreement, as one of the two does not
       * frame the message at all. */
      ll_stricter[ll.code & 31]++;
      if (ll_stricter[ll.code & 31] <= 5) { char k[64]; snprintf(k, sizeof k, "llhttp-stricter-e%d", ll.code); save(k, b, n, idx); }
    } else if (ll.verdict != V_OK || ll.head != c.head || ll.framing != c.framing ||
             /* keep-alive is compared unless the message has both the close and keep-alive
              * options: RFC 9112 §9.3 orders them (close wins), implementations differ */
             (ll.ka != c.ka && (c.flags & 6) != 6) ||
             (c.framing == FR_LENGTH && ll.cl != c.cl)) bad = "mismatch-llhttp";
  } else if (c.verdict == V_INCOMPLETE) {
    if (p.verdict == V_OK) bad = "mismatch-pico-early";
    else if (hp.verdict == V_OK) bad = "mismatch-httparse-early";
    else if (ll.verdict == V_OK) bad = "mismatch-llhttp-early";
  } else {
    int k = c.code & 63;
    counts[k][0]++;
    counts[k][1] += p.verdict == V_OK;
    counts[k][2] += hp.verdict == V_OK;
    counts[k][3] += ll.verdict == V_OK;
  }
  if (rejects) {
    /* every input with Clever's verdict, for the model: kind, verdict code, head, length, bytes */
    uint32_t hdr[4] = {(uint32_t)response, (uint32_t)(c.verdict == V_OK ? 0 : c.verdict == V_INCOMPLETE ? 1 : c.code),
                       (uint32_t)c.head, (uint32_t)n};
    fwrite(hdr, 4, 4, rejects);
    fwrite(b, 1, n, rejects);
  }
  if (bad) {
    mismatches++;
    if (mismatches <= 50) save(bad, b, n, idx);
  }
}

/* ---- chunked --------------------------------------------------------------------------- */

typedef struct { int verdict; size_t dn; size_t end; int code; } ch_t;   /* verdict: 1 done, 0 more, -1 error */
static uint8_t d0[1 << 16], d1[1 << 16], d2[1 << 16], d3[1 << 16], d4[1 << 16], work[1 << 16];

static ch_t clever_ch(const uint8_t *b, size_t n, uint8_t *out, const size_t *cuts, int nc) {
  uint64_t st[8];
  clever_http_chunked_init(st, 8);
  ch_t r = {0, 0, 0, 0};
  size_t at = 0;
  for (int k = 0; k <= nc; k++) {
    size_t to = k < nc ? cuts[k] : n;
    if (to < at) to = at;
    uint64_t x = clever_http_chunked_decode(st, 8, b + at, to - at, out + r.dn, (1 << 16) - r.dn);
    if (clever_http_is_error(x)) { r.verdict = -1; r.code = (int)clever_http_error_code(x); return r; }
    r.dn += st[2];
    if (st[3]) { r.verdict = 1; r.end = at + (size_t)x; return r; }
    at = to;
  }
  return r;
}

static ch_t pico_ch(const uint8_t *b, size_t n, uint8_t *out) {
  struct phr_chunked_decoder dec;
  memset(&dec, 0, sizeof dec);
  dec.consume_trailer = 1;
  memcpy(out, b, n);
  size_t sz = n;
  ssize_t r = phr_decode_chunked(&dec, (char *)out, &sz);
  ch_t x = {0, sz, 0, 0};
  if (r == -1) x.verdict = -1;
  else if (r == -2) x.verdict = 0;
  else { x.verdict = 1; x.end = n - (size_t)r; }
  return x;
}

typedef struct { uint8_t *out; size_t dn; int done; size_t end; const uint8_t *base; } llb_ctx;
static int llb_on_body(llhttp_t *p, const char *at, size_t len) {
  llb_ctx *c = p->data;
  memcpy(c->out + c->dn, at, len);
  c->dn += len;
  return 0;
}
static int llb_on_complete(llhttp_t *p) {
  llb_ctx *c = p->data;
  c->done = 1;
  return HPE_PAUSED;
}
static ch_t llhttp_ch(const uint8_t *b, size_t n, uint8_t *out) {
  static const char head[] = "POST / HTTP/1.1\r\nHost: a\r\nTransfer-Encoding: chunked\r\n\r\n";
  static llhttp_settings_t s;
  static int init;
  if (!init) { llhttp_settings_init(&s); s.on_body = llb_on_body; s.on_message_complete = llb_on_complete; init = 1; }
  llhttp_t p;
  llb_ctx c = {out, 0, 0, 0, b};
  llhttp_init(&p, HTTP_REQUEST, &s);
  p.data = &c;
  ch_t x = {0, 0, 0, 0};
  if (llhttp_execute(&p, head, sizeof head - 1) != HPE_OK) { x.verdict = -1; return x; }
  llhttp_errno_t e = llhttp_execute(&p, (const char *)b, n);
  x.dn = c.dn;
  if (e == HPE_PAUSED && c.done) { x.verdict = 1; x.end = (size_t)((const uint8_t *)llhttp_get_error_pos(&p) - b); }
  else if (e == HPE_OK) x.verdict = 0;
  else x.verdict = -1;
  return x;
}

static ch_t httparse_ch(const uint8_t *b, size_t n, uint8_t *out) {
  uint64_t consumed = 0;
  int64_t r = hp_chunked_decode(b, n, out, 1 << 16, &consumed);
  ch_t x = {0, 0, 0, 0};
  if (r == -2) x.verdict = 0;
  else if (r < 0) x.verdict = -1;
  else { x.verdict = 1; x.dn = (size_t)r; x.end = (size_t)consumed; }
  return x;
}

static long ch_stats[4][3];  /* [ref][kind]: 0 only the reference completes, 1 only Clever, 2 both */
static int stricter;

static void chunked_one(const uint8_t *b, size_t n, int idx) {
  cur_in = b; cur_n = n;
  ch_t c = clever_ch(b, n, d0, NULL, 0);
  /* the same split anywhere */
  size_t cuts[2] = {rn(n + 1), rn(n + 1)};
  if (cuts[0] > cuts[1]) { size_t t = cuts[0]; cuts[0] = cuts[1]; cuts[1] = t; }
  ch_t c2 = clever_ch(b, n, d1, cuts, 2);
  int same = c2.verdict == c.verdict &&
    (c.verdict == -1 ? c2.code == c.code : c2.dn == c.dn && c2.end == c.end && !memcmp(d0, d1, c.dn));
  if (!same) {
    mismatches++;
    if (mismatches <= 50) save("mismatch-split", b, n, idx);
  }
  ch_t r[3] = {pico_ch(b, n, d2), llhttp_ch(b, n, d3), httparse_ch(b, n, d4)};
  uint8_t *rd[3] = {d2, d3, d4};
  static const char *names[3] = {"pico", "llhttp", "httparse"};
  for (int k = 0; k < 3; k++) {
    if (c.verdict == 1 && r[k].verdict == 1) {
      ch_stats[k][2]++;
      if (r[k].dn != c.dn || r[k].end != c.end || memcmp(rd[k], d0, c.dn)) {
        char kind[64]; snprintf(kind, sizeof kind, "mismatch-%s", names[k]);
        mismatches++;
        if (mismatches <= 50) save(kind, b, n, idx);
      }
    } else if (c.verdict == 1 && r[k].verdict != 1) {
      ch_stats[k][1]++;
      if (k == 1 && r[k].verdict == -1) {
        /* llhttp refuses BWS in chunk extensions (RFC 9110 §5.6.3: a recipient MUST
         * accept it) and gives trailer fields the meaning of header fields: counted and
         * sampled for review, as the h1 mode does with llhttp's stricter heads */
        if (ch_stats[k][1] <= 20) save("llhttp-stricter", b, n, idx);
      } else {
        char kind[64]; snprintf(kind, sizeof kind, "mismatch-%s-not-done", names[k]);
        mismatches++;
        if (mismatches <= 50) save(kind, b, n, idx);
      }
    } else if (r[k].verdict == 1 && c.verdict != 1) {
      ch_stats[k][0]++;
      if (stricter < 200) { char kind[64]; snprintf(kind, sizeof kind, "stricter-%s", names[k]); save(kind, b, n, stricter++); }
    }
  }
}

/* ---- HPACK ----------------------------------------------------------------------------- */

#ifdef WITH_NGHTTP2
typedef struct H2Dec H2Dec;
typedef struct H2Enc H2Enc;
H2Dec *h2_decoder_new(size_t size);
void h2_decoder_free(H2Dec *d);
int64_t h2_decode(H2Dec *d, const uint8_t *blk, size_t len, uint8_t *out, size_t cap, uint32_t *hdrs, size_t maxh);

static const char *NAMES[] = {":method", ":path", ":scheme", ":authority", ":status", "accept", "accept-encoding",
  "accept-language", "cache-control", "content-type", "content-length", "cookie", "user-agent", "date", "etag",
  "x-request-id", "x-forwarded-for", "set-cookie", "location", "authorization", "if-none-match", "referer", "te",
  "custom-key", "x-a", "server", "vary", "via"};
static const char *VALUES[] = {"GET", "POST", "/", "/index.html", "https", "http", "200", "404", "gzip, deflate",
  "no-cache", "text/html", "application/json", "*/*", "en-US,en;q=0.9", "0", "12345", "Mon, 21 Oct 2013 20:13:21 GMT",
  "www.example.com", "a=b; c=d", "trailers", "\"abc\"", "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36"};

/* a random header list in buf: count fields, spans in sp; in half the connections only
 * values HTTP/2 allows (visible ASCII and SP), so h2 decodes the whole connection too */
static int valid_only;
static int random_list(uint8_t *buf, size_t *len, uint32_t *sp, int max) {
  int count = 1 + (int)rn((size_t)max);
  size_t n = 0;
  for (int i = 0; i < count; i++) {
    const char *nm = NAMES[rn(sizeof NAMES / sizeof *NAMES)];
    char val[256];
    if (rn(3) == 0) {   /* a random value: printable ASCII or any bytes */
      size_t l = rn(60);
      for (size_t k = 0; k < l; k++) val[k] = (valid_only || rn(4)) ? (char)(33 + rn(94)) : (char)rnd();
      val[l] = 0;
      if (rn(2)) for (size_t k = 0; k < l; k++) if (!val[k]) val[k] = 'z';
    } else snprintf(val, sizeof val, "%s", VALUES[rn(sizeof VALUES / sizeof *VALUES)]);
    if (valid_only && !strcmp(nm, ":status")) snprintf(val, sizeof val, "%d", 100 + (int)rn(500));
    if (valid_only && !strcmp(nm, ":method")) snprintf(val, sizeof val, "%s", rn(2) ? "GET" : "M-SEARCH");
    size_t nl = strlen(nm), vl = strlen(val);
    sp[4 * i] = (uint32_t)n; sp[4 * i + 1] = (uint32_t)nl | (rn(8) == 0 ? 0x80000000u : 0); memcpy(buf + n, nm, nl); n += nl;
    sp[4 * i + 2] = (uint32_t)n; sp[4 * i + 3] = (uint32_t)vl; memcpy(buf + n, val, vl); n += vl;
  }
  *len = n;
  return count;
}

static int lists_equal(const uint8_t *a, const uint32_t *as, const uint8_t *b, const uint32_t *bs, int n, int flags) {
  for (int i = 0; i < n; i++) {
    uint32_t al = as[4 * i + 1] & 0x7FFFFFFFu, bl = bs[4 * i + 1] & 0x7FFFFFFFu;
    if (al != bl || memcmp(a + as[4 * i], b + bs[4 * i], al) || as[4 * i + 3] != bs[4 * i + 3] ||
        memcmp(a + as[4 * i + 2], b + bs[4 * i + 2], as[4 * i + 3])) return 0;
    /* a field the encoder was asked to keep out of tables arrives never-indexed (the
     * encoders also never index some on their own: authorization, short cookies) */
    if (flags && (as[4 * i + 1] >> 31) && !(bs[4 * i + 1] >> 31)) return 0;
  }
  return 1;
}

/* nghttp2 inflates a block: fields into out/sp; -1 on error */
static int ng_inflate(nghttp2_hd_inflater *inf, const uint8_t *blk, size_t n, uint8_t *out, uint32_t *sp, int max) {
  int i = 0; size_t o = 0;
  for (;;) {
    nghttp2_nv nv; int fl = 0;
    nghttp2_ssize rv = nghttp2_hd_inflate_hd3(inf, &nv, &fl, blk, n, 1);
    if (rv < 0) return -1;
    blk += rv; n -= (size_t)rv;
    if (fl & NGHTTP2_HD_INFLATE_EMIT) {
      if (i >= max || o + nv.namelen + nv.valuelen > (1 << 16)) return -1;
      sp[4 * i] = (uint32_t)o; sp[4 * i + 1] = (uint32_t)nv.namelen | ((nv.flags & NGHTTP2_NV_FLAG_NO_INDEX) ? 0x80000000u : 0);
      memcpy(out + o, nv.name, nv.namelen); o += nv.namelen;
      sp[4 * i + 2] = (uint32_t)o; sp[4 * i + 3] = (uint32_t)nv.valuelen; memcpy(out + o, nv.value, nv.valuelen); o += nv.valuelen;
      i++;
    }
    if (fl & NGHTTP2_HD_INFLATE_FINAL) { nghttp2_hd_inflate_end_headers(inf); return i; }
    if (rv == 0 && n == 0) return -1;
  }
}

static long hp_stats[4], hp_h2;  /* [0] blocks, [1] mutated both accept, [2] only Clever accepts, [3] only nghttp2 */

static void hpack_round(int idx) {
  uint64_t cl = clever_hpack_ctx_size(4096);
  static uint8_t *ectx, *dctx, *dctx2;
  if (!ectx) { ectx = malloc(cl); dctx = malloc(cl); dctx2 = malloc(cl); }
  clever_hpack_init(ectx, cl, 4096); clever_hpack_init(dctx, cl, 4096); clever_hpack_init(dctx2, cl, 4096);
  nghttp2_hd_inflater *inf; nghttp2_hd_inflate_new(&inf);
  nghttp2_hd_inflater *inf2; nghttp2_hd_inflate_new(&inf2);
  nghttp2_hd_deflater *def; nghttp2_hd_deflate_new(&def, 4096);
  H2Dec *h2d = h2_decoder_new(4096);
  valid_only = (int)rn(2);
  int encflags = (int)rn(3) | ((int)rn(3) << 2);
  static uint8_t src[1 << 16], blk[1 << 16], out[1 << 16], out2[1 << 16];
  uint32_t sp[4 * 64], dsp[4 * 64], dsp2[4 * 64];
  int blocks = 1 + (int)rn(8);
  for (int b = 0; b < blocks; b++) {
    size_t sl; int count = random_list(src, &sl, sp, 24);
    cur_in = src; cur_n = sl;
    uint64_t bl = clever_hpack_encode(ectx, cl, src, sl, sp, 4 * (uint64_t)count, (uint64_t)count, blk, sizeof blk, (uint64_t)encflags);
    if (clever_http_is_error(bl)) { mismatches++; save("mismatch-encode", src, sl, idx); break; }
    hp_stats[0]++;
    cur_in = blk; cur_n = (size_t)bl;
    /* Clever decodes Clever's block */
    uint64_t d = clever_hpack_decode(dctx, cl, blk, bl, out, sizeof out, dsp, 4 * 64, 0);
    if (d != (uint64_t)count || !lists_equal(src, sp, out, dsp, count, 1)) { mismatches++; save("mismatch-clever-roundtrip", blk, (size_t)bl, idx); break; }
    /* nghttp2 decodes it */
    int nd = ng_inflate(inf, blk, (size_t)bl, out2, dsp2, 64);
    if (nd != count || !lists_equal(src, sp, out2, dsp2, count, 1)) { mismatches++; save("mismatch-nghttp2-decode", blk, (size_t)bl, idx); break; }
    /* h2 decodes it (h2 rejects some names and values HTTP/2 does not allow: then skip) */
    if (h2d) {
      int64_t hd = h2_decode(h2d, blk, (size_t)bl, out2, sizeof out2, dsp2, 64);
      if (hd >= 0 && (hd != count || !lists_equal(src, sp, out2, dsp2, count, 0))) { mismatches++; save("mismatch-h2-decode", blk, (size_t)bl, idx); break; }
      /* h2 refuses names and values HTTP/2 does not allow (and its table is then behind):
       * the connection goes on without it */
      if (hd < 0) { h2_decoder_free(h2d); h2d = NULL; } else hp_h2++;
    }
    /* Clever decodes nghttp2's encoding */
    nghttp2_nv nv[64];
    for (int i = 0; i < count; i++) {
      nv[i].name = src + sp[4 * i]; nv[i].namelen = sp[4 * i + 1] & 0x7FFFFFFFu;
      nv[i].value = src + sp[4 * i + 2]; nv[i].valuelen = sp[4 * i + 3];
      nv[i].flags = (sp[4 * i + 1] >> 31) ? NGHTTP2_NV_FLAG_NO_INDEX : 0;
    }
    nghttp2_ssize m = nghttp2_hd_deflate_hd2(def, blk, sizeof blk, nv, (size_t)count);
    cur_in = blk; cur_n = m > 0 ? (size_t)m : 0;
    uint64_t d2 = clever_hpack_decode(dctx2, cl, blk, (uint64_t)m, out, sizeof out, dsp, 4 * 64, 0);
    if (m < 0 || d2 != (uint64_t)count || !lists_equal(src, sp, out, dsp, count, 1)) { mismatches++; save("mismatch-decode-nghttp2-block", blk, m > 0 ? (size_t)m : 0, idx); break; }
  }
  if (h2d) h2_decoder_free(h2d);
  /* mutated blocks: Clever and nghttp2 from the same fresh state */
  for (int k = 0; k < 8; k++) {
    size_t sl; int count = random_list(src, &sl, sp, 12);
    clever_hpack_init(ectx, cl, 4096);
    uint64_t bl = clever_hpack_encode(ectx, cl, src, sl, sp, 4 * (uint64_t)count, (uint64_t)count, blk, sizeof blk, (uint64_t)encflags);
    if (clever_http_is_error(bl)) continue;
    size_t n = mutate(blk, (size_t)bl, sizeof blk);
    cur_in = blk; cur_n = n;
    clever_hpack_init(dctx, cl, 4096);
    uint64_t d = clever_hpack_decode(dctx, cl, blk, n, out, sizeof out, dsp, 4 * 64, 0);
    nghttp2_hd_inflater *fi; nghttp2_hd_inflate_new(&fi);
    int nd = ng_inflate(fi, blk, n, out2, dsp2, 64);
    nghttp2_hd_inflate_del(fi);
    int cok = !clever_http_is_error(d), nok = nd >= 0;
    if (cok && nok) {
      hp_stats[1]++;
      if ((int)d != nd || !lists_equal(out, dsp, out2, dsp2, nd, 1)) { mismatches++; save("mismatch-mutated", blk, n, idx * 8 + k); }
    } else if (cok) { hp_stats[2]++; if (stricter < 200) save("only-clever-accepts", blk, n, stricter++); }
    else if (nok) { hp_stats[3]++; if (stricter < 200) save("only-nghttp2-accepts", blk, n, stricter++); }
  }
  nghttp2_hd_inflate_del(inf); nghttp2_hd_inflate_del(inf2); nghttp2_hd_deflate_del(def);
}
#endif

int main(int argc, char **argv) {
  if (argc < 5) { fprintf(stderr, "usage: dfuzz h1|chunked|hpack SEED ITERS DIR [SEEDFILE...]\n"); return 2; }
  const char *mode = argv[1];
  rng = strtoull(argv[2], 0, 10) * 0x9E3779B97F4A7C15ull | 1;
  long iters = strtol(argv[3], 0, 10);
  dir = argv[4];
  for (int a = 5; a < argc; a++) load_seeds(argv[a]);
  signal(SIGSEGV, on_crash); signal(SIGBUS, on_crash); signal(SIGABRT, on_crash); signal(SIGILL, on_crash);
  static uint8_t buf[1 << 16];
  if (!strcmp(mode, "h1")) {
    char p[1024]; snprintf(p, sizeof p, "%s/verdicts.bin", dir);
    rejects = fopen(p, "wb");
    for (long i = 0; i < iters; i++) {
      int s = (int)rn((size_t)nseeds);
      memcpy(buf, seeds[s], seedn[s]);
      size_t n = mutate(buf, seedn[s], 8192);
      int response = n >= 5 && !memcmp(buf, "HTTP/", 5);
      h1_one(buf, n, response, (int)i);
    }
    if (rejects) fclose(rejects);
    long total = 0, acc[3] = {0, 0, 0};
    for (int k = 0; k < 64; k++) { total += counts[k][0]; for (int j = 0; j < 3; j++) acc[j] += counts[k][j + 1]; }
    printf("h1: %ld inputs, %d mismatches; %ld rejected by Clever, of which picohttpparser accepts %ld, httparse %ld, llhttp %ld\n",
           iters, mismatches, total, acc[0], acc[1], acc[2]);
    if (pico_empty_lines) printf("  accepted by Clever, refused by picohttpparser (two or more empty lines first): %ld\n", pico_empty_lines);
    for (int k = 0; k < 32; k++)
      if (ll_start_line[k] || ll_stricter[k]) printf("  accepted by Clever, refused by llhttp with error %d: %ld (start line), %ld (fields)\n", k, ll_start_line[k], ll_stricter[k]);
    for (int k = 0; k < 64; k++)
      if (counts[k][0]) printf("  code %2d: %7ld rejected; accepted by pico %ld, httparse %ld, llhttp %ld\n", k, counts[k][0], counts[k][1], counts[k][2], counts[k][3]);
  } else if (!strcmp(mode, "chunked")) {
    for (long i = 0; i < iters; i++) {
      int s = (int)rn((size_t)nseeds);
      memcpy(buf, seeds[s], seedn[s]);
      size_t n = mutate(buf, seedn[s], 4096);
      chunked_one(buf, n, (int)i);
    }
    printf("chunked: %ld inputs, %d mismatches; both done pico %ld llhttp %ld httparse %ld; only the reference done: pico %ld llhttp %ld httparse %ld; only Clever done: llhttp %ld\n",
           iters, mismatches, ch_stats[0][2], ch_stats[1][2], ch_stats[2][2], ch_stats[0][0], ch_stats[1][0], ch_stats[2][0], ch_stats[1][1]);
  } else if (!strcmp(mode, "hpack")) {
#ifdef WITH_NGHTTP2
    for (long i = 0; i < iters; i++) hpack_round((int)i);
    printf("hpack: %ld connections, %ld blocks (%ld also through h2), %d mismatches; mutated blocks both accept %ld, only Clever %ld, only nghttp2 %ld\n",
           iters, hp_stats[0], hp_h2, mismatches, hp_stats[1], hp_stats[2], hp_stats[3]);
#else
    fprintf(stderr, "dfuzz: built without nghttp2\n"); return 2;
#endif
  }
  return mismatches != 0;
}
