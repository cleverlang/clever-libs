// The differential checker: every case of an oracle file (tests/oracle) through the
// C build of clever-regex, compared with Rust regex's verdict field by field: rejection,
// group count, is_match, the number of find_iter matches, the spans of find_next, and
// the captures of the first 64 matches (captures_iter's iteration, replayed here).
//
//   check [-q] [-v] [-k KNOWN] FILE...    exit 1 on any difference
//   check -u FILE                         Unicode class checks (oracle uclass): each
//                                         pattern's members over every scalar value
//
// -x FLAGS: or these compile flags into every case's (-x 128: the PCRE flag). Where the
// program compiled with them is byte for byte the one compiled without, every field must
// still be Rust's; a pattern they give another meaning (PCRE syntax: a look-around, a
// back-reference, `x{2,}+` possessive) or that only they accept is counted, not compared.
//
// -k KNOWN: a file of `hex(pattern)` lines whose rejection differs for a documented reason
// (README, "Differences"): such a case is counted, not failed.
// -p PRIVATE: the same for differences under responsible disclosure (a suspected upstream
// bug, reported privately): any field may differ; the list is kept outside the repository. A size limit is counted
// apart too: Rust's CompiledTooBig (verdict BIG) against a program clever-regex builds, or
// clever-regex's E_TOO_BIG (code 19) against a regex Rust builds; both limits are
// documented (Rust: 10 MiB of NFA; clever-regex: 32,768 NFA states per direction).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "clever_regex.h"

static int unhex(const char *s, size_t n, uint8_t *out) {
  if (n == 1 && s[0] == '-') return 0;
  for (size_t i = 0; i + 1 < n; i += 2) {
    unsigned v;
    sscanf(s + i, "%2x", &v);
    out[i / 2] = (uint8_t)v;
  }
  return (int)(n / 2);
}

static void show(const char *what, const uint8_t *b, int n) {
  fprintf(stderr, "  %s: \"", what);
  for (int i = 0; i < n; i++) {
    if (b[i] == '\n') fputs("\\n", stderr);
    else if (b[i] == '\t') fputs("\\t", stderr);
    else if (b[i] < 32 || b[i] >= 127) fprintf(stderr, "\\x%02x", b[i]);
    else fputc(b[i], stderr);
  }
  fprintf(stderr, "\"\n");
}

static char **known; static int nknown;
static char **priv; static int npriv;
static int in_list(char **l, int n, const char *hexpat, size_t len) {
  for (int i = 0; i < n; i++) if (strlen(l[i]) == len && !memcmp(l[i], hexpat, len)) return 1;
  return 0;
}
static int is_known(const char *hexpat, size_t n) { return in_list(known, nknown, hexpat, n); }
static void read_list(const char *file, char ***l, int *n) {
  FILE *k = fopen(file, "r");
  char b[65536];
  while (k && fgets(b, sizeof b, k)) {
    b[strcspn(b, "\r\n")] = 0;
    if (!b[0] || b[0] == '#') continue;
    *l = realloc(*l, sizeof(char *) * (*n + 1));
    (*l)[(*n)++] = strdup(b);
  }
  if (k) fclose(k);
}

static int check_classes(const char *file);

int main(int argc, char **argv) {
  int quiet = 0, verbose = 0, ai = 1;
  uint32_t xflags = 0;
  if (argc == 3 && !strcmp(argv[1], "-u")) return check_classes(argv[2]);
  while (ai < argc && argv[ai][0] == '-') {
    if (!strcmp(argv[ai], "-q")) quiet = 1;
    else if (!strcmp(argv[ai], "-v")) verbose = 1;
    else if (!strcmp(argv[ai], "-k") && ai + 1 < argc) read_list(argv[++ai], &known, &nknown);
    else if (!strcmp(argv[ai], "-p") && ai + 1 < argc) read_list(argv[++ai], &priv, &npriv);
    else if (!strcmp(argv[ai], "-x") && ai + 1 < argc) xflags = (uint32_t)atoi(argv[++ai]);
    ai++;
  }
  uint64_t csize = clever_regex_compile_size();
  uint8_t *prog = malloc(csize), *prog0 = xflags ? malloc(csize) : NULL;
  size_t wscap = 0; uint8_t *ws = NULL;
  long xmeaning = 0;
  long cases = 0, bad = 0, rejected = 0, knownd = 0, matches = 0, sized = 0, privd = 0, unspec = 0, xacc = 0;
  static char line[1 << 20];
  static uint8_t pat[1 << 19], hay[1 << 19];
  static char got[1 << 16];
  uint64_t *slots = malloc(16 * 8192);
  for (; ai < argc; ai++) {
    FILE *f = fopen(argv[ai], "r");
    if (!f) { perror(argv[ai]); return 2; }
    while (fgets(line, sizeof line, f)) {
      line[strcspn(line, "\r\n")] = 0;
      char *fld[8]; int nf = 0;
      for (char *p = line; nf < 8; ) {
        fld[nf++] = p;
        char *t = strchr(p, '\t');
        if (!t) break;
        *t = 0; p = t + 1;
      }
      if (nf < 4) continue;
      cases++;
      int plen = unhex(fld[0], strlen(fld[0]), pat);
      uint32_t flags = (uint32_t)atoi(fld[1]) | xflags;
      int hlen = unhex(fld[2], strlen(fld[2]), hay);
      int want_big = !strcmp(fld[3], "BIG");
      int want_err = want_big || !strcmp(fld[3], "ERR");
      // (with -x: first without the flags, the program kept, then with them in the same
      // buffer, so that bytes neither compile writes are the same in both)
      uint64_t used0 = 0;
      if (xflags) {
        memset(prog, 0xA5, 4096);
        used0 = clever_regex_compile(prog, csize, pat, (uint64_t)plen, flags & ~xflags);
        if (!clever_regex_is_error(used0)) memcpy(prog0, prog, used0);
      }
      memset(prog, 0xA5, 4096);
      uint64_t used = clever_regex_compile(prog, csize, pat, (uint64_t)plen, flags);
      int got_err = clever_regex_is_error(used);
      if (xflags && !got_err && (used0 != used || memcmp(prog, prog0, used))) {
        if (want_err) xacc++; else xmeaning++;
        if (getenv("XSHOW")) show(want_err ? "accepted with -x" : "another meaning with -x", pat, plen);
        continue;
      }
      int got_big = got_err && clever_regex_error_code(used) == 19;
      if (want_big && got_big) { rejected++; continue; }
      if (got_err != want_err || (want_err && (want_big != got_big))) {
        if (is_known(fld[0], strlen(fld[0]))) { knownd++; continue; }
        if (want_big || got_big) {
          sized++;
          if (verbose) { fprintf(stderr, "size limit: rust %s, clever %s\n", fld[3], got_big ? "E_TOO_BIG" : got_err ? "ERR" : "OK"); show("pattern", pat, plen); }
          continue;
        }
        if (got_err == want_err) { rejected++; continue; }
        bad++;
        fprintf(stderr, "DIFF compile: rust %s, clever %s (code %llu)\n", want_err ? "rejects" : "accepts",
                got_err ? "rejects" : "accepts", (unsigned long long)clever_regex_error_code(used));
        show("pattern", pat, plen);
        fprintf(stderr, "  flags: %u\n", flags);
        continue;
      }
      if (got_err) { rejected++; continue; }
      if (!strcmp(fld[3], "UNSPEC")) {
        // compiled by both: the group count only (Rust's searches are unspecified here)
        if (nf < 5 || (long)clever_regex_group_count(prog, used) != atol(fld[4])) {
          bad++;
          fprintf(stderr, "DIFF groups (unspecified search)\n");
          show("pattern", pat, plen);
        } else unspec++;
        continue;
      }
      if (nf < 8) { fprintf(stderr, "bad line\n"); return 2; }
      uint64_t need = clever_regex_ws_size(prog, used);
      if (clever_regex_is_error(need)) {
        bad++;
        fprintf(stderr, "DIFF program: compiled, but its check fails (code %llu)\n", (unsigned long long)clever_regex_error_code(need));
        show("pattern", pat, plen);
        fprintf(stderr, "  flags: %u\n", flags);
        continue;
      }
      if (need > wscap) { free(ws); ws = calloc(1, need); wscap = need; }
      long ng = atol(fld[4]), wm = atol(fld[5]), wc = atol(fld[6]);
      const char *wcaps = fld[7];
      long gng = (long)clever_regex_group_count(prog, used);
      long gm = (long)clever_regex_is_match(prog, used, hay, (uint64_t)hlen, ws, wscap);
      long gc = (long)clever_regex_count(prog, used, hay, (uint64_t)hlen, ws, wscap);
      // captures_iter, replayed
      size_t o = 0; got[0] = 0;
      uint64_t at = 0, last = UINT64_MAX; int k = 0;
      while (k < 64) {
        uint64_t r = clever_regex_captures_at(prog, used, hay, (uint64_t)hlen, at, (uint8_t *)slots, 16 * 8192, ws, wscap);
        if (r != 1) break;
        if (slots[0] == slots[1] && slots[1] == last) {
          if (at >= (uint64_t)hlen) break;
          r = clever_regex_captures_at(prog, used, hay, (uint64_t)hlen, at + 1, (uint8_t *)slots, 16 * 8192, ws, wscap);
          if (r != 1) break;
        }
        if (k) got[o++] = ';';
        for (long g = 0; g < gng && o < sizeof got - 64; g++) {
          if (g) got[o++] = '|';
          if (slots[2 * g] == UINT64_MAX) got[o++] = '-';
          else o += (size_t)sprintf(got + o, "%llu,%llu", (unsigned long long)slots[2 * g], (unsigned long long)slots[2 * g + 1]);
        }
        got[o] = 0;
        at = slots[1]; last = slots[1]; k++;
      }
      if (!k) strcpy(got, "-");
      // find_next: the same spans as group 0
      uint8_t iter[16] = {0}; uint64_t span[2];
      long fn = 0; int fbad = 0; const char *cp = wcaps;
      while (clever_regex_find_next(prog, used, hay, (uint64_t)hlen, iter, 16, (uint8_t *)span, 16, ws, wscap) == 1) {
        if (fn < 64 && strcmp(wcaps, "-")) {
          unsigned long long s, e;
          if (sscanf(cp, "%llu,%llu", &s, &e) != 2 || s != span[0] || e != span[1]) fbad = 1;
          cp = strchr(cp, ';'); cp = cp ? cp + 1 : "";
        }
        fn++;
        if (fn > hlen + 2) { fbad = 1; break; }
      }
      matches += wc;
      if (gng != ng || gm != wm || gc != wc || strcmp(got, wcaps) || fn != wc || fbad) {
        if (in_list(priv, npriv, fld[0], strlen(fld[0]))) { privd++; continue; }
        bad++;
        fprintf(stderr, "DIFF search\n");
        show("pattern", pat, plen);
        fprintf(stderr, "  flags: %u\n", flags);
        show("haystack", hay, hlen);
        fprintf(stderr, "  rust:   groups %ld is_match %ld count %ld caps %s\n", ng, wm, wc, wcaps);
        fprintf(stderr, "  clever: groups %ld is_match %ld count %ld caps %s find_next %ld%s\n", gng, gm, gc, got, fn, fbad ? " (spans differ)" : "");
      } else if (verbose) {
        show("ok", pat, plen);
      }
    }
    fclose(f);
  }
  if (!quiet || bad)
    printf("%ld cases: %ld differences, %ld rejected by both, %ld known differences, %ld size-limit differences, %ld matches compared%s\n",
           cases, bad, rejected, knownd, sized, matches, "");
  if (privd) printf("  %ld differences under responsible disclosure (private list)\n", privd);
  if (xflags) printf("  flags %u: %ld patterns Rust rejects accepted, %ld given another meaning (their programs differ); every other case compared\n", xflags, xacc, xmeaning);
  if (unspec) printf("  %ld cases whose searches Rust leaves unspecified (UTF-8 mode, not UTF-8, can match empty): compile and groups checked\n", unspec);
  return bad ? 1 : 0;
}

// The UTF-8 encoding of every scalar value, in order, and the offset of each.
static uint8_t *all_scalars(size_t *len, uint32_t **cp_at) {
  uint8_t *b = malloc(4 * 0x110000);
  *cp_at = malloc(sizeof(uint32_t) * (4 * 0x110000 + 1));
  size_t n = 0;
  for (uint32_t c = 0; c <= 0x10FFFF; c++) {
    if (c >= 0xD800 && c <= 0xDFFF) continue;
    size_t at = n;
    if (c < 0x80) b[n++] = (uint8_t)c;
    else if (c < 0x800) { b[n++] = 0xC0 | (c >> 6); b[n++] = 0x80 | (c & 63); }
    else if (c < 0x10000) { b[n++] = 0xE0 | (c >> 12); b[n++] = 0x80 | ((c >> 6) & 63); b[n++] = 0x80 | (c & 63); }
    else { b[n++] = 0xF0 | (c >> 18); b[n++] = 0x80 | ((c >> 12) & 63); b[n++] = 0x80 | ((c >> 6) & 63); b[n++] = 0x80 | (c & 63); }
    for (size_t k = at; k < n; k++) (*cp_at)[k] = c;
  }
  *len = n;
  return b;
}

// For each line `hex(pattern) \t ranges|ERR` of `oracle uclass`: compiled in UTF-8 and
// Unicode mode (flags 96), the pattern's matches over every scalar value are exactly the
// class's members (each match one scalar value), in both directions of the search.
static int check_classes(const char *file) {
  FILE *f = fopen(file, "r");
  if (!f) { perror(file); return 2; }
  size_t hlen; uint32_t *cp_at;
  uint8_t *hay = all_scalars(&hlen, &cp_at);
  uint64_t csize = clever_regex_compile_size();
  uint8_t *prog = malloc(csize);
  size_t wscap = 0; uint8_t *ws = NULL;
  static char line[1 << 22];
  static uint8_t pat[1 << 16];
  uint32_t *want = malloc(sizeof(uint32_t) * 2 * 0x110000);
  long n = 0, bad = 0, members = 0;
  while (fgets(line, sizeof line, f)) {
    line[strcspn(line, "\r\n")] = 0;
    char *tab = strchr(line, '\t');
    if (!tab) continue;
    *tab = 0;
    n++;
    int plen = unhex(line, strlen(line), pat);
    const char *rs = tab + 1;
    uint64_t used = clever_regex_compile(prog, csize, pat, (uint64_t)plen, 96);
    int want_err = !strcmp(rs, "ERR");
    if (clever_regex_is_error(used) != want_err) {
      bad++;
      fprintf(stderr, "DIFF class compile: rust %s, clever %s (code %llu)\n", want_err ? "rejects" : "accepts",
              want_err ? "accepts" : "rejects", (unsigned long long)clever_regex_error_code(used));
      show("pattern", pat, plen);
      continue;
    }
    if (want_err) continue;
    // the expected ranges
    // (scalar values: a range spanning the surrogates splits around them; a range of only
    // surrogates is nothing; ranges merge only when numerically adjacent, as regex-syntax's)
    long nw = 0;
    for (const char *c = rs; *c && *c != '-'; ) {
      unsigned lo, hi;
      if (sscanf(c, "%x-%x", &lo, &hi) != 2) break;
      unsigned parts[4] = {lo, hi, 1, 0}; int np = 1;
      if (lo <= 0xD7FF && hi >= 0xE000) { parts[1] = 0xD7FF; parts[2] = 0xE000; parts[3] = hi; np = 2; }
      else if (lo >= 0xD800 && hi <= 0xDFFF) np = 0;
      for (int q = 0; q < np; q++) {
        unsigned a = parts[2 * q], b = parts[2 * q + 1];
        if (nw && want[2 * nw - 1] + 1 == a) want[2 * nw - 1] = b;
        else { want[2 * nw] = a; want[2 * nw + 1] = b; nw++; }
      }
      c = strchr(c, ','); if (!c) break; c++;
    }
    uint64_t need = clever_regex_ws_size(prog, used);
    if (need > wscap) { free(ws); ws = calloc(1, need); wscap = need; }
    // the matches, merged into ranges of scalar values
    uint8_t iter[16] = {0}; uint64_t span[2];
    long ng = 0; int fail = 0; uint32_t glo = 0, ghi = 0; int open = 0;
    long w = 0;
    while (clever_regex_find_next(prog, used, hay, hlen, iter, 16, (uint8_t *)span, 16, ws, wscap) == 1) {
      if (span[0] >= span[1] || span[1] > hlen || (span[1] < hlen && cp_at[span[1]] == cp_at[span[1] - 1]) ||
          cp_at[span[0]] != cp_at[span[1] - 1] || (span[0] > 0 && cp_at[span[0] - 1] == cp_at[span[0]])) { fail = 1; break; }
      uint32_t c = cp_at[span[0]];
      members++;
      if (open && c == ghi + 1) { ghi = c; continue; }
      if (open) {
        if (w >= nw || want[2 * w] != glo || want[2 * w + 1] != ghi) { fail = 1; break; }
        w++;
      }
      glo = ghi = c; open = 1; ng++;
    }
    if (!fail && open) {
      if (w >= nw || want[2 * w] != glo || want[2 * w + 1] != ghi) fail = 1;
      else w++;
    }
    if (!fail && w != nw) fail = 1;
    if (fail) {
      bad++;
      fprintf(stderr, "DIFF class members (range %ld of %ld; got %X-%X)\n", w, nw, glo, ghi);
      show("pattern", pat, plen);
    }
  }
  fclose(f);
  printf("%ld classes: %ld differences, %ld members compared\n", n, bad, members);
  return bad ? 1 : 0;
}
