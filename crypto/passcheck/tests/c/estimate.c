// The C build (out/dist/clever_passwd.c) against zxcvbn's estimates: each line of CASES is a
// password (UTF-16LE hex, "-" for empty), zxcvbn's guesses as the double's bits (hex) and its
// score, written by tests/diff.mjs (CASES_OUT=...). Lower-casing is the core's own (ASCII), so
// cases with other letters are skipped. Also checks the error paths (short buffers, a corrupt
// dictionary) return codes. Run natively and under ASan/UBSan.
//   estimate DICT CASES
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "passwd.h"

static uint8_t *slurp(const char *path, size_t *n) {
  FILE *f = fopen(path, "rb"); if (!f) { perror(path); exit(2); }
  fseek(f, 0, SEEK_END); *n = (size_t)ftell(f); fseek(f, 0, SEEK_SET);
  uint8_t *b = malloc(*n + 1); if (fread(b, 1, *n, f) != *n) exit(2); fclose(f); return b;
}
int main(int argc, char **argv) {
  if (argc < 3) { fprintf(stderr, "usage: estimate DICT CASES\n"); return 2; }
  size_t dn, cn; uint8_t *dict = slurp(argv[1], &dn); char *cases = (char *)slurp(argv[2], &cn); cases[cn] = 0;
  uint64_t wsz = clever_passwd_ws_size(), osz = clever_passwd_out_size();
  uint8_t *ws = malloc(wsz), *out = malloc(osz), pw[1024];
  long n = 0, skipped = 0, bad = 0;
  for (char *line = strtok(cases, "\n"); line; line = strtok(NULL, "\n")) {
    char hex[2100]; unsigned long long want; int score;
    if (sscanf(line, "%2099s %llx %d", hex, &want, &score) != 3) continue;
    size_t len = strcmp(hex, "-") == 0 ? 0 : strlen(hex) / 2;
    int ascii = 1;
    for (size_t i = 0; i < len; i++) { unsigned v; sscanf(hex + 2 * i, "%2x", &v); pw[i] = (uint8_t)v; }
    for (size_t i = 0; i + 1 < len; i += 2) if (pw[i + 1] != 0 || pw[i] >= 128) ascii = 0;
    if (!ascii) { skipped++; continue; }
    uint64_t r = clever_passwd_estimate(out, osz, pw, len, pw, 0, NULL, 0, dict, dn, 2026, ws, wsz);
    uint64_t got; memcpy(&got, out + 8, 8);
    if (r != 0 || got != want || out[60] != score) { if (bad++ < 10) printf("DIFF %s: r=%llu guesses %016llx want %016llx score %d want %d\n", hex, (unsigned long long)r, (unsigned long long)got, want, out[60], score); }
    n++;
  }
  // error paths
  if (clever_passwd_estimate(out, osz, pw, 4, pw, 0, NULL, 0, dict, dn, 2026, ws, wsz - 1) != 1) { bad++; puts("short workspace accepted"); }
  if (clever_passwd_estimate(out, osz - 1, pw, 4, pw, 0, NULL, 0, dict, dn, 2026, ws, wsz) != 2) { bad++; puts("short result accepted"); }
  dict[0] ^= 1;
  if (clever_passwd_estimate(out, osz, pw, 4, pw, 0, NULL, 0, dict, dn, 2026, ws, wsz) != 3) { bad++; puts("corrupt dictionary accepted"); }
  dict[0] ^= 1;
  // a corrupt trie body: wrong answers allowed, a crash is not
  for (size_t k = 600; k < dn; k += 997) dict[k] ^= (uint8_t)(k * 31);
  clever_passwd_estimate(out, osz, (const uint8_t *)"p\0a\0s\0s\0w\0o\0r\0d\0", 16, pw, 0, NULL, 0, dict, dn, 2026, ws, wsz);
  printf("estimate (C): %ld passwords as zxcvbn, %ld differing (%ld non-ASCII skipped); error paths checked\n", n - bad, bad, skipped);
  return bad != 0;
}
