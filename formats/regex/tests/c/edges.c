// The C ABI's boundary cases, run under ASan/UBSan by the gate:
//   - buffers too small (program, workspace, span, slots, iterator) give errors;
//   - empty and NULL inputs, starts beyond the haystack, the empty pattern;
//   - a workspace moved between programs gives each program's own answers;
//   - patterns at the limits (too long, invalid UTF-8, nesting);
//   - programs whose bytes are corrupted (header kept, so they pass the checks, or not):
//     every search returns, whatever it returns. Totality on untrusted programs.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "clever_regex.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "edges.c:%d: %s\n", __LINE__, #c); fails++; } } while (0)

static uint64_t cs;
static uint8_t *cbuf;

static uint64_t compile_flags(const char *pat, uint8_t **prog, uint32_t flags) {
  uint64_t u = clever_regex_compile(cbuf, cs, (const uint8_t *)pat, strlen(pat), flags);
  if (clever_regex_is_error(u)) return u;
  *prog = malloc(u);
  memcpy(*prog, cbuf, u);
  return u;
}
static uint64_t compile(const char *pat, uint8_t **prog) { return compile_flags(pat, prog, 0); }

static uint64_t count(uint8_t *prog, uint64_t plen, const char *hay, uint8_t *ws, uint64_t wlen) {
  return clever_regex_count(prog, plen, (const uint8_t *)hay, strlen(hay), ws, wlen);
}

int main(void) {
  cs = clever_regex_compile_size();
  cbuf = malloc(cs);
  // the program buffer must be COMPILE_SIZE bytes
  uint64_t r = clever_regex_compile(cbuf, cs - 1, (const uint8_t *)"a", 1, 0);
  CHECK(clever_regex_is_error(r));
  CHECK(clever_regex_is_error(clever_regex_compile(NULL, 0, NULL, 0, 0)));
  // the empty pattern matches the empty string everywhere
  uint8_t *pe; uint64_t le = compile("", &pe);
  CHECK(!clever_regex_is_error(le));
  uint64_t we = clever_regex_ws_size(pe, le);
  uint8_t *ws = calloc(1, we);
  CHECK(count(pe, le, "abc", ws, we) == 4);
  CHECK(clever_regex_count(pe, le, NULL, 0, ws, we) == 1);
  CHECK(clever_regex_is_match(pe, le, NULL, 0, ws, we) == 1);
  // a workspace too small, a program too short or not a program
  CHECK(clever_regex_is_error(clever_regex_count(pe, le, (const uint8_t *)"a", 1, ws, we - 1)));
  CHECK(clever_regex_is_error(clever_regex_count(pe, le - 1, (const uint8_t *)"a", 1, ws, we)));
  CHECK(clever_regex_is_error(clever_regex_count(NULL, 0, (const uint8_t *)"a", 1, ws, we)));
  CHECK(clever_regex_is_error(clever_regex_ws_size(cbuf, 16)));
  // output buffers too small (a workspace sized for each program from here on)
  uint8_t *pa; uint64_t la = compile("(a)(b)?", &pa);
  free(ws); we = clever_regex_ws_size(pa, la); ws = calloc(1, we);
  uint64_t span[2], slots[6]; uint8_t iter[16] = {0};
  CHECK(clever_regex_is_error(clever_regex_find_at(pa, la, (const uint8_t *)"ab", 2, 0, (uint8_t *)span, 15, ws, we)));
  CHECK(clever_regex_is_error(clever_regex_captures_at(pa, la, (const uint8_t *)"ab", 2, 0, (uint8_t *)slots, 47, ws, we)));
  CHECK(clever_regex_is_error(clever_regex_find_next(pa, la, (const uint8_t *)"ab", 2, iter, 15, (uint8_t *)span, 16, ws, we)));
  CHECK(clever_regex_captures_at(pa, la, (const uint8_t *)"ab", 2, 0, (uint8_t *)slots, 48, ws, we) == 1);
  CHECK(slots[0] == 0 && slots[1] == 2 && slots[2] == 0 && slots[3] == 1 && slots[4] == 1 && slots[5] == 2);
  CHECK(clever_regex_captures_at(pa, la, (const uint8_t *)"ac", 2, 0, (uint8_t *)slots, 48, ws, we) == 1);
  CHECK(slots[4] == UINT64_MAX && slots[5] == UINT64_MAX);
  // starts beyond the haystack
  CHECK(clever_regex_find_at(pa, la, (const uint8_t *)"ab", 2, 3, (uint8_t *)span, 16, ws, we) == 0);
  CHECK(clever_regex_find_at(pa, la, (const uint8_t *)"ab", 2, UINT64_MAX, (uint8_t *)span, 16, ws, we) == 0);
  CHECK(clever_regex_captures_at(pa, la, (const uint8_t *)"ab", 2, UINT64_MAX, (uint8_t *)slots, 48, ws, we) == 0);
  // find_next walks the matches once, then keeps answering 0
  uint8_t *pw; uint64_t lw = compile("\\w+", &pw);
  free(ws); we = clever_regex_ws_size(pw, lw); ws = calloc(1, we);
  memset(iter, 0, sizeof iter);
  int k = 0;
  while (clever_regex_find_next(pw, lw, (const uint8_t *)"ab cd ef", 8, iter, 16, (uint8_t *)span, 16, ws, we) == 1) k++;
  CHECK(k == 3);
  CHECK(clever_regex_find_next(pw, lw, (const uint8_t *)"ab cd ef", 8, iter, 16, (uint8_t *)span, 16, ws, we) == 0);
  // one workspace, several programs in turn: each gets its own answers
  uint8_t *pd; uint64_t ld = compile("\\d+", &pd);
  uint64_t big = clever_regex_ws_size(pw, lw);
  if (clever_regex_ws_size(pd, ld) > big) big = clever_regex_ws_size(pd, ld);
  uint8_t *ws2 = calloc(1, big);
  for (int i = 0; i < 4; i++) {
    CHECK(count(pw, lw, "ab 12 cd 3", ws2, big) == 4);
    CHECK(count(pd, ld, "ab 12 cd 3", ws2, big) == 2);
  }
  // limits: too long, invalid UTF-8, nesting
  char *longp = malloc(40000); memset(longp, 'a', 39999); longp[39999] = 0;
  CHECK(clever_regex_is_error(clever_regex_compile(cbuf, cs, (const uint8_t *)longp, 39999, 0)));
  CHECK(clever_regex_is_error(clever_regex_compile(cbuf, cs, (const uint8_t *)"a\xff", 2, 0)));
  CHECK(clever_regex_is_error(clever_regex_compile(cbuf, cs, (const uint8_t *)"\xc3", 1, 0)));
  char deep[1200]; int d = 0;
  for (int i = 0; i < 300; i++) deep[d++] = '(';
  deep[d++] = 'a';
  for (int i = 0; i < 300; i++) deep[d++] = ')';
  CHECK(clever_regex_is_error(clever_regex_compile(cbuf, cs, (const uint8_t *)deep, (uint64_t)d, 0)));
  CHECK(clever_regex_is_error(clever_regex_compile(cbuf, cs, (const uint8_t *)"a{1000000}", 10, 0)));
  // corrupted programs: every byte position, several values; searches must return
  // (the last two in PCRE mode: its section and its backtracking search, whose budget
  // bounds each run however the program is corrupted)
  const char *pats[] = {"(a|b)*c\\b", "[a-z]+@[a-z]+\\.com", "(?i)hello|world", "x{2,5}y", "\\d{4}-\\d{2}",
                        "(\\w+)@(?=abc)\\w+\\.(?>c\\w+)", "(?<=[a-z] )(\\w)\\w*+(?!x)\\K\\1?"};
  const uint32_t pflags[] = {0, 0, 0, 0, 0, 128, 162};
  const char *hay = "aabbc xyz@abc.com HELLO world 2026-11 xxxxy";
  long runs = 0;
  for (int pi = 0; pi < 7; pi++) {
    uint8_t *pp; uint64_t lp = compile_flags(pats[pi], &pp, pflags[pi]);
    CHECK(!clever_regex_is_error(lp));
    uint64_t wl = clever_regex_ws_size(pp, lp);
    uint8_t *w = calloc(1, wl + 4096);
    uint8_t *bad = malloc(lp);
    uint64_t stride = lp > 30000 ? lp / 4000 : lp > 4000 ? 7 : 1;
    for (uint64_t at = 24; at < lp; at += stride) {
      for (int v = 0; v < 3; v++) {
        memcpy(bad, pp, lp);
        bad[at] = (uint8_t)(v == 0 ? 0xFF : v == 1 ? 0x00 : bad[at] ^ 0x5A);
        // a changed id: the workspace resets for the corrupted program
        bad[16] ^= (uint8_t)(at * 31 + v);
        uint64_t s[2 * 8], it[2] = {0, 0};
        (void)clever_regex_count(bad, lp, (const uint8_t *)hay, strlen(hay), w, wl + 4096);
        (void)clever_regex_is_match(bad, lp, (const uint8_t *)hay, strlen(hay), w, wl + 4096);
        (void)clever_regex_captures_at(bad, lp, (const uint8_t *)hay, strlen(hay), 0, (uint8_t *)s, sizeof s, w, wl + 4096);
        (void)clever_regex_find_next(bad, lp, (const uint8_t *)hay, strlen(hay), (uint8_t *)it, 16, (uint8_t *)s, 16, w, wl + 4096);
        runs++;
      }
    }
    free(bad); free(w); free(pp);
  }
  printf("edges: %s (%ld corrupted programs run)\n", fails ? "FAILED" : "all passed", runs);
  return fails ? 1 : 0;
}
