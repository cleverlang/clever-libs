/* The HTTP/1 references behind one interface, for tests/c/cases.c, tests/c/dfuzz.c and
 * bench/c/bench.c: picohttpparser (out/ref, tools/fetch_refs.sh), llhttp 9.4.4 (out/ref,
 * built from its release C) and httparse 1.10.1 (bench/rust, through C entry points), and
 * Clever (out/dist/clever_http.c). Each fills a msg_t from one call on a whole buffer.
 *
 * llhttp parses with callbacks: the spans are recorded from on_method, on_url,
 * on_header_field and on_header_value (the parts of a span split across calls are joined).
 * The tests feed it one byte at a time, so the head ends at the byte on which
 * on_headers_complete runs with llhttp's checks after it passing (llhttp_msg); the benchmark
 * gives it whole heads. llhttp runs with its defaults: no lenient flag set. */
#pragma once
#include <stdint.h>
#include <string.h>
#include "clever_http.h"
#include "picohttpparser.h"
#include "llhttp.h"

enum { MAXH = 128 };
enum { V_ERROR = -1, V_INCOMPLETE = 0, V_OK = 1 };
enum { FR_LENGTH = 0, FR_CHUNKED = 1, FR_UNTIL_CLOSE = 2, FR_NONE = 3, FR_UNKNOWN = 9 };

typedef struct {
  int verdict;
  int code;                       /* Clever's error code, or the reference's error number */
  size_t head;                    /* the head's length when V_OK */
  int minor, status;
  size_t mo, ml, to, tl;          /* method / target (request); reason (response, to/tl) */
  int nh;
  uint32_t h[4 * MAXH];           /* name off, len, value off, len */
  int framing;                    /* FR_*; FR_UNKNOWN when the reference does not say */
  uint64_t cl;
  int ka;                         /* keep-alive, or -1 when the reference does not say */
  uint64_t flags;                 /* Clever's flags (info[9]) */
} msg_t;

/* ---- Clever ---------------------------------------------------------------------------- */

static void clever_msg(const uint8_t *b, size_t n, int response, size_t cap, msg_t *m) {
  uint64_t info[16];
  memset(m, 0, sizeof *m);
  uint64_t r = response ? clever_http_parse_response(b, n, info, 16, m->h, 4 * (cap < MAXH ? cap : MAXH))
                        : clever_http_parse_request(b, n, info, 16, m->h, 4 * (cap < MAXH ? cap : MAXH));
  if (clever_http_is_incomplete(r)) { m->verdict = V_INCOMPLETE; return; }
  if (clever_http_is_error(r)) { m->verdict = V_ERROR; m->code = (int)clever_http_error_code(r); return; }
  m->verdict = V_OK;
  m->head = (size_t)r;
  m->minor = (int)info[5];
  m->nh = (int)info[6];
  m->framing = (int)info[7];
  m->cl = info[8];
  m->ka = (int)(info[9] & 1);
  m->flags = info[9];
  if (response) { m->status = (int)info[11]; m->to = info[3]; m->tl = info[4]; }
  else { m->mo = info[1]; m->ml = info[2]; m->to = info[3]; m->tl = info[4]; }
}

/* ---- picohttpparser -------------------------------------------------------------------- */

static void pico_msg(const uint8_t *b, size_t n, int response, size_t cap, msg_t *m) {
  struct phr_header hd[MAXH];
  size_t nh = cap < MAXH ? cap : MAXH;
  int minor = -1, r;
  memset(m, 0, sizeof *m);
  m->framing = FR_UNKNOWN;
  m->ka = -1;
  if (response) {
    int status; const char *msg; size_t ml;
    r = phr_parse_response((const char *)b, n, &minor, &status, &msg, &ml, hd, &nh, 0);
    if (r > 0) { m->status = status; m->to = ml ? (size_t)((const uint8_t *)msg - b) : 0; m->tl = ml; }
  } else {
    const char *meth, *path; size_t ml, pl;
    r = phr_parse_request((const char *)b, n, &meth, &ml, &path, &pl, &minor, hd, &nh, 0);
    if (r > 0) { m->mo = (size_t)((const uint8_t *)meth - b); m->ml = ml; m->to = (size_t)((const uint8_t *)path - b); m->tl = pl; }
  }
  if (r == -2) { m->verdict = V_INCOMPLETE; return; }
  if (r < 0) { m->verdict = V_ERROR; m->code = r; return; }
  m->verdict = V_OK;
  m->head = (size_t)r;
  m->minor = minor;
  m->nh = (int)nh;
  for (size_t i = 0; i < nh; i++) {
    m->h[4 * i] = hd[i].name ? (uint32_t)((const uint8_t *)hd[i].name - b) : 0;
    m->h[4 * i + 1] = (uint32_t)hd[i].name_len;
    m->h[4 * i + 2] = hd[i].value_len ? (uint32_t)((const uint8_t *)hd[i].value - b) : 0;
    m->h[4 * i + 3] = (uint32_t)hd[i].value_len;
  }
}

/* ---- httparse (bench/rust) ------------------------------------------------------------- */

int64_t hp_parse_request(const uint8_t *buf, size_t len, uint64_t *info, uint32_t *hdrs, size_t max);
int64_t hp_parse_response(const uint8_t *buf, size_t len, uint64_t *info, uint32_t *hdrs, size_t max);
int64_t hp_chunked_decode(const uint8_t *src, size_t len, uint8_t *dst, size_t cap, uint64_t *consumed);

static void httparse_msg(const uint8_t *b, size_t n, int response, size_t cap, msg_t *m) {
  uint64_t info[6] = {0};
  memset(m, 0, sizeof *m);
  m->framing = FR_UNKNOWN;
  m->ka = -1;
  size_t c = cap < MAXH ? cap : MAXH;
  int64_t r = response ? hp_parse_response(b, n, info, m->h, c) : hp_parse_request(b, n, info, m->h, c);
  if (r == -2) { m->verdict = V_INCOMPLETE; return; }
  if (r < 0) { m->verdict = V_ERROR; m->code = (int)r; return; }
  m->verdict = V_OK;
  m->head = (size_t)r;
  if (response) { m->minor = (int)info[0]; m->status = (int)info[1]; m->to = info[2]; m->tl = info[3]; m->nh = (int)info[4]; }
  else { m->mo = info[0]; m->ml = info[1]; m->to = info[2]; m->tl = info[3]; m->minor = (int)info[4]; m->nh = (int)info[5]; }
}

/* ---- llhttp ---------------------------------------------------------------------------- */

typedef struct {
  const uint8_t *base;
  msg_t *m;
  int in_value;   /* the last span was a value (a field span starts the next header) */
  int done;
  size_t cap;
} ll_ctx;

static int ll_on_method(llhttp_t *p, const char *at, size_t len) {
  ll_ctx *c = p->data;
  if (c->m->ml == 0) c->m->mo = (size_t)((const uint8_t *)at - c->base);
  c->m->ml += len;
  return 0;
}
static int ll_on_url(llhttp_t *p, const char *at, size_t len) {
  ll_ctx *c = p->data;
  if (c->m->tl == 0) c->m->to = (size_t)((const uint8_t *)at - c->base);
  c->m->tl += len;
  return 0;
}
static int ll_on_status(llhttp_t *p, const char *at, size_t len) {
  ll_ctx *c = p->data;
  if (c->m->tl == 0) c->m->to = (size_t)((const uint8_t *)at - c->base);
  c->m->tl += len;
  return 0;
}
static int ll_on_field(llhttp_t *p, const char *at, size_t len) {
  ll_ctx *c = p->data;
  msg_t *m = c->m;
  if (c->in_value || m->nh == 0) {
    if ((size_t)m->nh >= c->cap) return -1;
    m->nh++;
    m->h[4 * (m->nh - 1)] = (uint32_t)((const uint8_t *)at - c->base);
    m->h[4 * (m->nh - 1) + 1] = 0;
    m->h[4 * (m->nh - 1) + 2] = 0;
    m->h[4 * (m->nh - 1) + 3] = 0;
    c->in_value = 0;
  }
  m->h[4 * (m->nh - 1) + 1] += (uint32_t)len;
  return 0;
}
static int ll_on_value(llhttp_t *p, const char *at, size_t len) {
  ll_ctx *c = p->data;
  msg_t *m = c->m;
  if (m->nh == 0) return -1;
  if (!c->in_value) { m->h[4 * (m->nh - 1) + 2] = (uint32_t)((const uint8_t *)at - c->base); c->in_value = 1; }
  m->h[4 * (m->nh - 1) + 3] += (uint32_t)len;
  return 0;
}
/* what llhttp says of the head, read here: when the message has no body, llhttp completes it
 * in the same call and clears its flags for the next one */
static int ll_on_headers_complete(llhttp_t *p) {
  ll_ctx *c = p->data;
  msg_t *m = c->m;
  int response = p->type == HTTP_RESPONSE;
  c->done = 1;
  m->minor = p->http_minor;
  m->status = p->status_code;
  m->cl = p->content_length;
  m->ka = llhttp_should_keep_alive(p);
  if (response && (p->status_code < 200 || p->status_code == 204 || p->status_code == 304)) m->framing = FR_NONE;
  else if (p->flags & F_CHUNKED) m->framing = FR_CHUNKED;
  else if (p->flags & F_CONTENT_LENGTH) m->framing = FR_LENGTH;
  else m->framing = response ? FR_UNTIL_CLOSE : FR_LENGTH;
  return 0;
}

static void ll_settings_init(llhttp_settings_t *s) {
  llhttp_settings_init(s);
  s->on_method = ll_on_method;
  s->on_url = ll_on_url;
  s->on_status = ll_on_status;
  s->on_header_field = ll_on_field;
  s->on_header_value = ll_on_value;
  s->on_headers_complete = ll_on_headers_complete;
}

/* llhttp on b[0 .. n), one byte per llhttp_execute: the head ends at the byte on which
 * on_headers_complete runs and llhttp's own checks after it (Transfer-Encoding,
 * Content-Length, the version) pass. */
static void llhttp_msg_with(llhttp_t *p, const llhttp_settings_t *s, const uint8_t *b, size_t n, int response, size_t cap, msg_t *m) {
  (void)response;
  ll_ctx c = {b, m, 0, 0, cap < MAXH ? cap : MAXH};
  memset(m, 0, sizeof *m);
  llhttp_init(p, response ? HTTP_RESPONSE : HTTP_REQUEST, s);
  p->data = &c;
  for (size_t i = 0; i < n; i++) {
    llhttp_errno_t e = llhttp_execute(p, (const char *)b + i, 1);
    /* CONNECT and a 101 or an Upgrade end the HTTP/1 stream after the head: llhttp pauses */
    if (e == HPE_PAUSED_UPGRADE && c.done) e = HPE_OK;
    if (e != HPE_OK) { m->verdict = V_ERROR; m->code = (int)e; return; }
    if (c.done) {
      m->verdict = V_OK;
      m->head = i + 1;
      return;
    }
  }
  m->verdict = V_INCOMPLETE;
}

static void llhttp_msg(const uint8_t *b, size_t n, int response, size_t cap, msg_t *m) {
  static llhttp_settings_t s;
  static int init;
  static llhttp_t p;
  if (!init) { ll_settings_init(&s); init = 1; }
  llhttp_msg_with(&p, &s, b, n, response, cap, m);
}

static const char *verdict_name(int v) { return v == V_OK ? "ok" : v == V_INCOMPLETE ? "incomplete" : "error"; }
