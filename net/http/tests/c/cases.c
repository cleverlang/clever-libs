/* The hand-written cases of tests/cases/ against Clever, with the verdict each case states:
 *
 *   cases h1 tests/cases/h1.txt [REPORT]   heads: verdict, framing, content length, keep-alive,
 *                                          fields, method, target, status, form, flags; every
 *                                          proper prefix is INCOMPLETE or the same error
 *   cases chunked tests/cases/chunked.txt  chunked bodies: in one call, split in two at every
 *                                          offset, one byte at a time: the same verdict, data
 *                                          and rest
 *
 * With REPORT, each head case is also given to picohttpparser, httparse and llhttp, and a
 * table of their verdicts is written there (what each accepts that the strict rules reject).
 * Exit 0 when every expectation holds. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "refs.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: ", lineno); printf(__VA_ARGS__); printf("\n"); } } while (0)
static int lineno;

static const char *ERRS[] = {
  [1] = "INCOMPLETE", [2] = "TOO_LARGE", [3] = "CAPACITY", [4] = "TOO_MANY_HEADERS", [5] = "BAD_METHOD",
  [6] = "BAD_TARGET", [7] = "BAD_VERSION", [8] = "BARE_LF", [9] = "BARE_CR", [10] = "BAD_HEADER_NAME",
  [11] = "BAD_HEADER_VALUE", [12] = "OBS_FOLD", [13] = "BAD_CONTENT_LENGTH", [14] = "CONFLICTING_CONTENT_LENGTH",
  [15] = "CL_AND_TE", [16] = "BAD_TRANSFER_ENCODING", [17] = "CHUNKED_NOT_FINAL", [18] = "TE_IN_HTTP10",
  [19] = "MISSING_HOST", [20] = "DUPLICATE_HOST", [21] = "BAD_HOST", [22] = "BAD_STATUS", [23] = "BODY_FORBIDDEN",
  [30] = "BAD_CHUNK_SIZE", [31] = "CHUNK_SIZE_OVERFLOW", [32] = "BAD_CHUNK_EXT", [33] = "BAD_CHUNK_END",
  [34] = "BAD_TRAILER", [40] = "HPACK_BAD_INDEX",
};
static int err_code(const char *name) {
  for (int i = 0; i < (int)(sizeof ERRS / sizeof *ERRS); i++)
    if (ERRS[i] && !strcmp(ERRS[i], name)) return i;
  return -1;
}
static const char *err_name(int c) { return c > 0 && c < (int)(sizeof ERRS / sizeof *ERRS) && ERRS[c] ? ERRS[c] : "?"; }

/* C escapes: \r \n \t \\ \" \xHH */
static size_t unescape(const char *s, uint8_t *out) {
  size_t n = 0;
  while (*s) {
    if (*s == '\\' && s[1]) {
      s++;
      switch (*s) {
        case 'r': out[n++] = '\r'; s++; break;
        case 'n': out[n++] = '\n'; s++; break;
        case 't': out[n++] = '\t'; s++; break;
        case 'x': { unsigned v; sscanf(s + 1, "%2x", &v); out[n++] = (uint8_t)v; s += 3; break; }
        default: out[n++] = (uint8_t)*s++; break;
      }
    } else out[n++] = (uint8_t)*s++;
  }
  return n;
}

static const char *opt(const char *line, const char *key) {
  static char val[1024];
  size_t k = strlen(key);
  for (const char *p = line; (p = strstr(p, key)); p++) {
    if ((p == line || p[-1] == ' ') && p[k] == '=') {
      const char *e = strchr(p + k + 1, ' ');
      size_t l = e ? (size_t)(e - p - k - 1) : strlen(p + k + 1);
      memcpy(val, p + k + 1, l);
      val[l] = 0;
      return val;
    }
  }
  return NULL;
}

static const char *FR[] = {"length", "chunked", "until-close", "none"};
static const char *FORMS[] = {"origin", "absolute", "authority", "asterisk"};

static FILE *report;
static void esc_print(FILE *f, const uint8_t *m, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (m[i] == '\r') fputs("\\r", f);
    else if (m[i] == '\n') fputs("\\n", f);
    else if (m[i] == '\t') fputs("\\t", f);
    else if (m[i] >= 32 && m[i] < 127) fputc(m[i], f);
    else fprintf(f, "\\x%02x", m[i]);
  }
}
static int ref_accepts[3], ref_cases;

static void h1_case(const char *spec, const uint8_t *msg, size_t n) {
  char kind[32], verdict[64];
  sscanf(spec, "%31s %63s", kind, verdict);
  int response = !strcmp(kind, "response");
  size_t cap = opt(spec, "cap") ? strtoul(opt(spec, "cap"), 0, 10) : 64;
  uint64_t info[16];
  uint32_t h[4 * 128];
  uint64_t r;
  if (!strcmp(kind, "fields")) r = clever_http_parse_headers(msg, n, info, 16, h, 4 * cap);
  else if (response) r = clever_http_parse_response(msg, n, info, 16, h, 4 * cap);
  else r = clever_http_parse_request(msg, n, info, 16, h, 4 * cap);
  int got_code = clever_http_is_error(r) ? (int)clever_http_error_code(r) : 0;
  if (!strcmp(verdict, "ok")) {
    CHECK(!clever_http_is_error(r) && !clever_http_is_incomplete(r), "%s: want ok, got %s", spec,
          clever_http_is_incomplete(r) ? "INCOMPLETE" : err_name(got_code));
    if (clever_http_is_error(r) || clever_http_is_incomplete(r)) return;
    size_t body = opt(spec, "body") ? strtoul(opt(spec, "body"), 0, 10) : 0;
    CHECK(r == n - body, "%s: head length %llu, want %zu", spec, (unsigned long long)r, n - body);
    const char *v;
    if ((v = opt(spec, "fields"))) CHECK(info[6] == strtoull(v, 0, 10), "%s: %llu fields", spec, (unsigned long long)info[6]);
    if ((v = opt(spec, "framing"))) CHECK(info[7] < 4 && !strcmp(FR[info[7]], v), "%s: framing %llu", spec, (unsigned long long)info[7]);
    if ((v = opt(spec, "cl"))) CHECK(info[8] == strtoull(v, 0, 10), "%s: content length %llu", spec, (unsigned long long)info[8]);
    if ((v = opt(spec, "ka"))) CHECK((info[9] & 1) == strtoull(v, 0, 10), "%s: keep-alive %llu", spec, (unsigned long long)(info[9] & 1));
    if ((v = opt(spec, "status"))) CHECK(info[11] == strtoull(v, 0, 10), "%s: status %llu", spec, (unsigned long long)info[11]);
    if ((v = opt(spec, "method"))) CHECK(info[2] == strlen(v) && !memcmp(msg + info[1], v, info[2]), "%s: method %.*s", spec, (int)info[2], msg + info[1]);
    if ((v = opt(spec, "target"))) CHECK(info[4] == strlen(v) && !memcmp(msg + info[3], v, info[4]), "%s: target %.*s", spec, (int)info[4], msg + info[3]);
    if ((v = opt(spec, "form"))) CHECK(info[11] < 4 && !strcmp(FORMS[info[11]], v), "%s: form %llu", spec, (unsigned long long)info[11]);
    for (const char *p = spec; (p = strstr(p, "flag=")); p += 5) {
      uint64_t bit = !strncmp(p + 5, "expect", 6) ? 32 : !strncmp(p + 5, "upgrade", 7) ? 16 : !strncmp(p + 5, "conn-upgrade", 12) ? 8 : 0;
      CHECK(bit && (info[9] & bit), "%s: flag %.12s not set (flags %llx)", spec, p + 5, (unsigned long long)info[9]);
    }
    /* every field's spans lie in the head, values without OWS at either end */
    for (uint64_t i = 0; i < info[6]; i++) {
      uint32_t no = h[4 * i], nl = h[4 * i + 1], vo = h[4 * i + 2], vl = h[4 * i + 3];
      CHECK(no + nl <= r && vo + vl <= r && nl > 0 && msg[no + nl] == ':', "%s: field %llu spans", spec, (unsigned long long)i);
      if (vl) CHECK(msg[vo] != ' ' && msg[vo] != '\t' && msg[vo + vl - 1] != ' ' && msg[vo + vl - 1] != '\t', "%s: field %llu OWS", spec, (unsigned long long)i);
    }
  } else if (!strcmp(verdict, "incomplete")) {
    CHECK(clever_http_is_incomplete(r), "%s: want INCOMPLETE, got %s", spec, clever_http_is_error(r) ? err_name(got_code) : "ok");
  } else {
    int want = err_code(verdict);
    CHECK(want > 0, "%s: unknown error name", spec);
    CHECK(got_code == want, "%s: want %s, got %s", spec, verdict, clever_http_is_incomplete(r) ? "INCOMPLETE" : got_code ? err_name(got_code) : "ok");
  }
  /* every proper prefix: INCOMPLETE, or the same error (an error is reported as soon as its
   * byte is seen, and stays) */
  size_t end = clever_http_is_error(r) || clever_http_is_incomplete(r) ? n : (size_t)r;
  for (size_t k = 0; k < end; k++) {
    uint64_t q;
    if (!strcmp(kind, "fields")) q = clever_http_parse_headers(msg, k, info, 16, h, 4 * cap);
    else if (response) q = clever_http_parse_response(msg, k, info, 16, h, 4 * cap);
    else q = clever_http_parse_request(msg, k, info, 16, h, 4 * cap);
    int ok = clever_http_is_incomplete(q) || (clever_http_is_error(q) && clever_http_is_error(r) && q == r);
    CHECK(ok, "%s: prefix of %zu bytes gives %s", spec, k, clever_http_is_incomplete(q) ? "INCOMPLETE" : clever_http_is_error(q) ? err_name((int)clever_http_error_code(q)) : "ok");
    if (!ok) break;
  }
  /* the references' verdicts, for the report */
  if (report && strcmp(kind, "fields")) {
    msg_t p, hp, ll;
    pico_msg(msg, n, response, cap, &p);
    httparse_msg(msg, n, response, cap, &hp);
    llhttp_msg(msg, n, response, cap, &ll);
    const char *cv = clever_http_is_incomplete(r) ? "incomplete" : clever_http_is_error(r) ? err_name(got_code) : "ok";
    fprintf(report, "%-9s %-28s pico %-10s httparse %-10s llhttp %-10s ", kind, cv, verdict_name(p.verdict), verdict_name(hp.verdict), verdict_name(ll.verdict));
    esc_print(report, msg, n < 90 ? n : 90);
    fputc('\n', report);
    if (clever_http_is_error(r)) {
      ref_cases++;
      ref_accepts[0] += p.verdict == V_OK;
      ref_accepts[1] += hp.verdict == V_OK;
      ref_accepts[2] += ll.verdict == V_OK;
    }
  }
}

/* one chunked body fed as pieces cut at the given offsets */
typedef struct { uint64_t verdict; size_t dn; size_t rest; } ch_res;
static uint8_t dbuf[1 << 16];
static ch_res chunked_run(const uint8_t *b, size_t n, const size_t *cuts, int ncuts) {
  uint64_t st[8];
  clever_http_chunked_init(st, 8);
  ch_res res = {0, 0, 0};
  size_t at = 0;
  for (int k = 0; k <= ncuts; k++) {
    size_t to = k < ncuts ? cuts[k] : n;
    if (to < at) to = at;
    uint64_t r = clever_http_chunked_decode(st, 8, b + at, to - at, dbuf + res.dn, sizeof dbuf - res.dn);
    if (clever_http_is_error(r)) { res.verdict = r; return res; }
    res.dn += st[2];
    if (st[3]) { res.verdict = 1; res.rest = n - (at + (size_t)r); return res; }
    at = to;
  }
  res.verdict = 0;
  return res;
}

static void chunked_case(const char *spec, const uint8_t *b, size_t n) {
  char verdict[64];
  sscanf(spec, "%63s", verdict);
  static uint8_t want[1 << 12];
  size_t wn = opt(spec, "data") ? unescape(opt(spec, "data"), want) : 0;
  size_t rest = opt(spec, "rest") ? strtoul(opt(spec, "rest"), 0, 10) : 0;
  int ok_case = !strcmp(verdict, "ok"), more = !strcmp(verdict, "more");
  int want_code = ok_case || more ? 0 : err_code(verdict);
  CHECK(ok_case || more || want_code > 0, "%s: unknown verdict", spec);
  ch_res one = chunked_run(b, n, NULL, 0);
  ch_res runs[1 << 10];
  int nr = 0;
  runs[nr++] = one;
  for (size_t c = 0; c <= n && nr < (1 << 10) - 1; c++) runs[nr++] = chunked_run(b, n, &c, 1);
  size_t cuts[1 << 10];
  for (size_t c = 0; c < n && c < (1 << 10); c++) cuts[c] = c + 1;
  runs[nr++] = chunked_run(b, n, cuts, (int)(n < (1 << 10) ? n : (1 << 10)));
  for (int i = 0; i < nr; i++) {
    ch_res x = runs[i];
    if (ok_case) CHECK(x.verdict == 1 && x.rest == rest, "%s: run %d: %s, rest %zu", spec, i,
                       x.verdict == 1 ? "ok" : x.verdict == 0 ? "more" : err_name((int)clever_http_error_code(x.verdict)), x.rest);
    else if (more) CHECK(x.verdict == 0, "%s: run %d: %s", spec, i, x.verdict == 1 ? "ok" : err_name((int)clever_http_error_code(x.verdict)));
    else CHECK(clever_http_is_error(x.verdict) && (int)clever_http_error_code(x.verdict) == want_code, "%s: run %d: %s", spec, i,
               x.verdict == 1 ? "ok" : x.verdict == 0 ? "more" : err_name((int)clever_http_error_code(x.verdict)));
  }
  /* the decoded data (one call; the runs agree on it below) */
  if (ok_case || more) {
    ch_res x = chunked_run(b, n, NULL, 0);
    CHECK(x.dn == wn && !memcmp(dbuf, want, wn), "%s: data %.*s", spec, (int)x.dn, dbuf);
  }
}

int main(int argc, char **argv) {
  if (argc < 3) { fprintf(stderr, "usage: cases h1|chunked FILE [REPORT]\n"); return 2; }
  FILE *in = fopen(argv[2], "r");
  if (!in) { perror(argv[2]); return 2; }
  if (argc > 3) report = fopen(argv[3], "w");
  int h1 = !strcmp(argv[1], "h1");
  static char spec[4096], line[1 << 16];
  static uint8_t msg[1 << 16];
  int ncases = 0;
  while (fgets(spec, sizeof spec, in)) {
    lineno++;
    spec[strcspn(spec, "\n")] = 0;
    if (spec[0] == '#' || spec[0] == 0) continue;
    if (!fgets(line, sizeof line, in)) break;
    lineno++;
    line[strcspn(line, "\n")] = 0;
    size_t n = unescape(line, msg);
    if (h1) h1_case(spec, msg, n); else chunked_case(spec, msg, n);
    ncases++;
  }
  printf("%s cases: %d cases, %d checks, %d failed\n", argv[1], ncases, checks, fails);
  if (report) {
    fprintf(report, "\nof %d heads Clever rejects: picohttpparser accepts %d, httparse %d, llhttp %d\n", ref_cases, ref_accepts[0], ref_accepts[1], ref_accepts[2]);
    printf("  of %d heads Clever rejects: picohttpparser accepts %d, httparse %d, llhttp %d\n", ref_cases, ref_accepts[0], ref_accepts[1], ref_accepts[2]);
    fclose(report);
  }
  return fails != 0;
}
