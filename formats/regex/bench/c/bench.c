// In-process benchmarks of the rows of bench/rows.tsv on three engines:
//   clever      clever-regex's C (clever_regex_*), one program and workspace per row
//   pcre2       PCRE2's interpreter (pcre2_match), no UTF mode
//   pcre2-jit   PCRE2's JIT (pcre2_jit_match)
// For each row and engine: one untimed run, then timed samples until MS milliseconds have
// passed (at least 3, at most 10000); a sample times enough runs to last 20 us, and counts
// their mean. Prints one line per row and engine:
//   row \t engine \t matches \t checksum \t best_ns \t median_ns \t bytes \t status
// status: ok, error (the pattern does not compile) or limit (PCRE2's match limit hit).
// The checksum sums group spans for captures rows and start + end of every match for spans
// rows (every match's span computed), so engines can be compared beyond the count.
//
//   bench [-u] [-P] ROWS CORPUSDIR MS ENGINE[,ENGINE...] [ROW-PREFIX]
// -u: every engine in its Unicode mode: clever-regex with flags 96 (Unicode, UTF-8 mode:
// regex::Regex's semantics), PCRE2 with PCRE2_UTF | PCRE2_UCP (the subject's UTF-8 checked
// once per corpus, as a Rust &str is; an empty match then moves on by a character).
// -P: clever-regex in PCRE mode (flag 128; bench/rows-pcre.tsv: look-arounds and
// back-references, which Rust regex does not have).
#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "clever_regex.h"

static uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

typedef struct { uint8_t *data; size_t len; char name[64]; } corpus_t;
static corpus_t corp[16]; static int ncorp;
static const char *cdir;
static int unicode;
static uint32_t xflags;

static corpus_t *load(const char *name) {
  for (int i = 0; i < ncorp; i++) if (!strcmp(corp[i].name, name)) return &corp[i];
  corpus_t *c = &corp[ncorp++];
  snprintf(c->name, sizeof c->name, "%s", name);
  if (!strncmp(name, "a*", 2)) {
    c->len = (size_t)atol(name + 2);
    c->data = malloc(c->len + 1);
    memset(c->data, 'a', c->len);
    return c;
  }
  if (!strcmp(name, "-")) { c->len = 0; c->data = malloc(1); return c; }
  char path[1024];
  snprintf(path, sizeof path, "%s/%s", cdir, name);
  FILE *f = fopen(path, "rb");
  if (!f) { perror(path); exit(2); }
  fseek(f, 0, SEEK_END); c->len = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
  c->data = malloc(c->len + 1);
  if (fread(c->data, 1, c->len, f) != c->len) exit(2);
  fclose(f);
  return c;
}

typedef struct { long matches; uint64_t sum; int status; } result_t;  // status 0 ok, 1 error, 2 limit

// ---------------------------------------------------------------- clever

typedef struct { uint8_t *prog; uint64_t plen; uint8_t *ws; uint64_t wlen; uint64_t ng; } clever_t;
static uint8_t *cbuf;

// compile into the shared compile buffer, then keep the program's bytes (what a caller
// does); the workspace is a separate step (Rust's Regex::new also makes its caches lazily)
static int clever_compile_only(clever_t *c, const char *pat) {
  uint64_t cs = clever_regex_compile_size();
  if (!cbuf) cbuf = malloc(cs);
  uint64_t used = clever_regex_compile(cbuf, cs, (const uint8_t *)pat, strlen(pat), (unicode ? 96u : 0u) | xflags);
  if (clever_regex_is_error(used)) return 0;
  c->prog = malloc(used); memcpy(c->prog, cbuf, used); c->plen = used;
  c->ws = NULL;
  return 1;
}

static int clever_compile(clever_t *c, const char *pat) {
  if (!clever_compile_only(c, pat)) return 0;
  c->wlen = clever_regex_ws_size(c->prog, c->plen);
  c->ws = calloc(1, c->wlen);
  c->ng = clever_regex_group_count(c->prog, c->plen);
  return 1;
}

static result_t clever_run(clever_t *c, const char *kind, const uint8_t *h, size_t n) {
  result_t r = {0, 0, 0};
  if (!strcmp(kind, "count")) {
    r.matches = (long)clever_regex_count(c->prog, c->plen, h, n, c->ws, c->wlen);
  } else if (!strcmp(kind, "ismatch")) {
    r.matches = (long)clever_regex_is_match(c->prog, c->plen, h, n, c->ws, c->wlen);
  } else if (!strcmp(kind, "spans")) {
    uint8_t iter[16] = {0}; uint64_t span[2];
    while (clever_regex_find_next(c->prog, c->plen, h, n, iter, 16, (uint8_t *)span, 16, c->ws, c->wlen) == 1) {
      r.matches++;
      r.sum += span[0] + span[1];
    }
  } else {
    uint64_t slots[64]; uint64_t at = 0, last = UINT64_MAX;
    for (;;) {
      if (clever_regex_captures_at(c->prog, c->plen, h, n, at, (uint8_t *)slots, sizeof slots, c->ws, c->wlen) != 1) break;
      if (slots[0] == slots[1] && slots[1] == last) {
        if (at >= n) break;
        if (clever_regex_captures_at(c->prog, c->plen, h, n, at + 1, (uint8_t *)slots, sizeof slots, c->ws, c->wlen) != 1) break;
      }
      for (uint64_t g = 0; g < c->ng; g++) if (slots[2 * g] != UINT64_MAX) r.sum += slots[2 * g + 1] - slots[2 * g];
      r.matches++;
      at = last = slots[1];
    }
  }
  return r;
}

static void clever_free(clever_t *c) { free(c->prog); free(c->ws); }

// ---------------------------------------------------------------- PCRE2

typedef struct { pcre2_code *re; pcre2_match_data *md; int jit; } pcre_t;

static int pcre_compile_(pcre_t *p, const char *pat, int jit) {
  int err; PCRE2_SIZE off;
  p->re = pcre2_compile((PCRE2_SPTR)pat, PCRE2_ZERO_TERMINATED, unicode ? (PCRE2_UTF | PCRE2_UCP) : 0, &err, &off, NULL);
  if (!p->re) return 0;
  p->jit = jit;
  if (jit && pcre2_jit_compile(p->re, PCRE2_JIT_COMPLETE) != 0) { pcre2_code_free(p->re); return 0; }
  p->md = pcre2_match_data_create_from_pattern(p->re, NULL);
  return 1;
}

static int pmatch(pcre_t *p, const uint8_t *h, size_t n, size_t at, uint32_t opts) {
  if (unicode) opts |= PCRE2_NO_UTF_CHECK;
  return p->jit ? pcre2_jit_match(p->re, h, n, at, opts, p->md, NULL) : pcre2_match(p->re, h, n, at, opts, p->md, NULL);
}

// find_iter as pcre2demo.c does it: after an empty match, retry at the same place with
// NOTEMPTY_ATSTART | ANCHORED, else move on by one byte
static result_t pcre_run(pcre_t *p, const char *kind, const uint8_t *h, size_t n) {
  result_t r = {0, 0, 0};
  int caps = !strcmp(kind, "captures");
  if (!strcmp(kind, "ismatch")) {
    int rc = pmatch(p, h, n, 0, 0);
    if (rc == PCRE2_ERROR_MATCHLIMIT || rc == PCRE2_ERROR_DEPTHLIMIT || rc == PCRE2_ERROR_HEAPLIMIT) r.status = 2;
    r.matches = rc > 0;
    return r;
  }
  size_t at = 0; uint32_t opts = 0;
  PCRE2_SIZE *ov = pcre2_get_ovector_pointer(p->md);
  while (at <= n) {
    int rc = pmatch(p, h, n, at, opts);
    if (rc == PCRE2_ERROR_NOMATCH) {
      if (opts == 0) break;
      opts = 0; at++;
      if (unicode) while (at < n && (h[at] & 0xC0) == 0x80) at++;
      continue;
    }
    if (rc < 0) { r.status = (rc == PCRE2_ERROR_MATCHLIMIT || rc == PCRE2_ERROR_DEPTHLIMIT || rc == PCRE2_ERROR_HEAPLIMIT) ? 2 : 1; break; }
    r.matches++;
    if (caps) { for (int g = 0; g < rc; g++) if (ov[2 * g] != PCRE2_UNSET) r.sum += ov[2 * g + 1] - ov[2 * g]; }
    else if (!strcmp(kind, "spans")) r.sum += ov[0] + ov[1];
    opts = (ov[0] == ov[1]) ? (PCRE2_NOTEMPTY_ATSTART | PCRE2_ANCHORED) : 0;
    at = ov[1];
  }
  return r;
}

static void pcre_free_(pcre_t *p) { pcre2_match_data_free(p->md); pcre2_code_free(p->re); }

// ---------------------------------------------------------------- driver

static int cmpu64(const void *a, const void *b) {
  uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
  return x < y ? -1 : x > y;
}

int main(int argc, char **argv) {
  for (;;) {
    if (argc > 1 && !strcmp(argv[1], "-u")) { unicode = 1; argv++; argc--; }
    else if (argc > 1 && !strcmp(argv[1], "-P")) { xflags = 128; argv++; argc--; }
    else break;
  }
  if (argc < 5) { fprintf(stderr, "usage: bench [-u] ROWS CORPUSDIR MS ENGINES [PREFIX]\n"); return 2; }
  cdir = argv[2];
  double ms = atof(argv[3]);
  const char *engines = argv[4];
  const char *prefix = argc > 5 ? argv[5] : "";
  FILE *f = fopen(argv[1], "r");
  if (!f) { perror(argv[1]); return 2; }
  char line[4096];
  static uint64_t times[10000];
  while (fgets(line, sizeof line, f)) {
    line[strcspn(line, "\r\n")] = 0;
    if (!line[0] || line[0] == '#') continue;
    char *name = strtok(line, "\t"), *kind = strtok(NULL, "\t"), *cname = strtok(NULL, "\t"), *pat = strtok(NULL, "");
    if (!name || !kind || !cname || !pat) continue;
    if (strncmp(name, prefix, strlen(prefix))) continue;
    corpus_t *c = load(cname);
    char elist[256]; snprintf(elist, sizeof elist, "%s", engines);
    for (char *save = NULL, *e = strtok_r(elist, ",", &save); e; e = strtok_r(NULL, ",", &save)) {
      int isc = !strcmp(e, "clever"), jit = !strcmp(e, "pcre2-jit");
      int nt = 0; result_t r = {0, 0, 0};
      uint64_t deadline = now_ns() + (uint64_t)(ms * 1e6);
      if (!strcmp(kind, "compile")) {
        while (nt < 10000 && (nt < 3 || now_ns() < deadline)) {
          uint64_t t0 = now_ns(); int ok;
          if (isc) { clever_t cr; ok = clever_compile_only(&cr, pat); if (ok) clever_free(&cr); }
          else { pcre_t pr; ok = pcre_compile_(&pr, pat, jit); if (ok) pcre_free_(&pr); }
          times[nt++] = now_ns() - t0;
          if (!ok) { r.status = 1; break; }
        }
        r.matches = r.status == 0;
      } else {
        clever_t cr; pcre_t pr;
        int ok = isc ? clever_compile(&cr, pat) : pcre_compile_(&pr, pat, jit);
        if (!ok) { r.status = 1; }
        else {
          r = isc ? clever_run(&cr, kind, c->data, c->len) : pcre_run(&pr, kind, c->data, c->len);
          // a sample is `batch` runs, enough for 20 us (the clock ticks every ~42 ns)
          int batch = 1;
          for (;;) {
            uint64_t t0 = now_ns();
            for (int b = 0; b < batch; b++) { if (isc) clever_run(&cr, kind, c->data, c->len); else pcre_run(&pr, kind, c->data, c->len); }
            if (now_ns() - t0 >= 20000 || batch >= (1 << 20)) break;
            batch *= 2;
          }
          while (nt < 10000 && (nt < 3 || now_ns() < deadline)) {
            uint64_t t0 = now_ns();
            result_t r2 = r;
            for (int b = 0; b < batch; b++) r2 = isc ? clever_run(&cr, kind, c->data, c->len) : pcre_run(&pr, kind, c->data, c->len);
            times[nt++] = (now_ns() - t0) / (uint64_t)batch;
            if (r2.matches != r.matches) { fprintf(stderr, "%s %s: unstable count\n", name, e); return 1; }
          }
          if (isc) clever_free(&cr); else pcre_free_(&pr);
        }
      }
      uint64_t best = 0, med = 0;
      if (nt) { qsort(times, (size_t)nt, sizeof times[0], cmpu64); best = times[0]; med = times[nt / 2]; }
      printf("%s\t%s\t%ld\t%llu\t%llu\t%llu\t%zu\t%s\n", name, e, r.matches, (unsigned long long)r.sum,
             (unsigned long long)best, (unsigned long long)med, c->len, r.status == 0 ? "ok" : r.status == 1 ? "error" : "limit");
      fflush(stdout);
    }
  }
  return 0;
}
