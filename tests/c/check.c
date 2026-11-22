// The differential checker: every case of an oracle file (tests/oracle) through the
// C build of clever-regex, compared with Rust regex's verdict field by field: rejection,
// group count, is_match, the number of find_iter matches, the spans of find_next, and
// the captures of the first 64 matches (captures_iter's iteration, replayed here).
//
//   check [-q] [-v] [-k KNOWN] FILE...    exit 1 on any difference
//
// -k KNOWN: a file of `hex(pattern)` lines whose rejection differs for a documented reason
// (README, "Differences"): such a case is counted, not failed.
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
static int is_known(const char *hexpat, size_t n) {
  for (int i = 0; i < nknown; i++) if (strlen(known[i]) == n && !memcmp(known[i], hexpat, n)) return 1;
  return 0;
}

int main(int argc, char **argv) {
  int quiet = 0, verbose = 0, ai = 1;
  while (ai < argc && argv[ai][0] == '-') {
    if (!strcmp(argv[ai], "-q")) quiet = 1;
    else if (!strcmp(argv[ai], "-v")) verbose = 1;
    else if (!strcmp(argv[ai], "-k") && ai + 1 < argc) {
      FILE *k = fopen(argv[++ai], "r");
      char l[65536];
      while (k && fgets(l, sizeof l, k)) {
        l[strcspn(l, "\r\n")] = 0;
        if (!l[0] || l[0] == '#') continue;
        known = realloc(known, sizeof(char *) * (nknown + 1));
        known[nknown++] = strdup(l);
      }
      if (k) fclose(k);
    }
    ai++;
  }
  uint64_t csize = clever_regex_compile_size();
  uint8_t *prog = malloc(csize);
  size_t wscap = 0; uint8_t *ws = NULL;
  long cases = 0, bad = 0, rejected = 0, knownd = 0, matches = 0;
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
      uint32_t flags = (uint32_t)atoi(fld[1]);
      int hlen = unhex(fld[2], strlen(fld[2]), hay);
      int want_err = !strcmp(fld[3], "ERR");
      memset(prog, 0xA5, 4096);
      uint64_t used = clever_regex_compile(prog, csize, pat, (uint64_t)plen, flags);
      int got_err = clever_regex_is_error(used);
      if (got_err != want_err) {
        if (is_known(fld[0], strlen(fld[0]))) { knownd++; continue; }
        bad++;
        fprintf(stderr, "DIFF compile: rust %s, clever %s (code %llu)\n", want_err ? "rejects" : "accepts",
                got_err ? "rejects" : "accepts", (unsigned long long)clever_regex_error_code(used));
        show("pattern", pat, plen);
        fprintf(stderr, "  flags: %u\n", flags);
        continue;
      }
      if (got_err) { rejected++; continue; }
      if (nf < 8) { fprintf(stderr, "bad line\n"); return 2; }
      uint64_t need = clever_regex_ws_size(prog, used);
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
    printf("%ld cases: %ld differences, %ld rejected by both, %ld known differences, %ld matches compared\n",
           cases, bad, rejected, knownd, matches);
  return bad ? 1 : 0;
}
