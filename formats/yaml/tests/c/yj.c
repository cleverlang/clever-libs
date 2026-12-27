// yj: YAML files to JSON with out/dist/clever_yaml.c (the C build), one line per file:
//   "<path>\t<code>\t<length>\n" then the JSON bytes and "\n" (code 0: ok)
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "clever_yaml.h"

int main(int argc, char **argv) {
  for (int i = 1; i < argc; i++) {
    FILE *f = fopen(argv[i], "rb");
    if (!f) { perror(argv[i]); return 2; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *s = malloc(n + 1);
    if (fread(s, 1, n, f) != (size_t)n) { perror(argv[i]); return 2; }
    fclose(f);
    uint64_t wn = clever_yaml_ws_size(n), sn = clever_yaml_sb_size(n), on = 3 * n + 64;
    uint64_t r = 0;
    uint64_t *ws = NULL; uint8_t *sb = NULL, *out = NULL;
    for (int t = 0; t < 40; t++) {
      ws = realloc(ws, wn * 8); sb = realloc(sb, sn); out = realloc(out, on);
      r = clever_yaml_to_json(s, n, ws, wn, sb, sn, out, on, 2, 0);
      if (!clever_yaml_is_error(r)) break;
      uint64_t c = clever_yaml_error_code(r);
      if (c == 63) wn *= 2; else if (c == 64) sn *= 2; else if (c == 65) on = clever_yaml_needed(ws, wn) + 64; else break;
    }
    if (clever_yaml_is_error(r)) {
      printf("%s\t%llu\t0\n\n", argv[i], (unsigned long long)clever_yaml_error_code(r));
    } else {
      printf("%s\t0\t%llu\n", argv[i], (unsigned long long)r);
      fwrite(out, 1, r, stdout);
      printf("\n");
    }
    free(s); free(ws); free(sb); free(out);
  }
  return 0;
}
