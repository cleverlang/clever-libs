// runall FLAGS FILE...: clever_md_to_html and clever_md_outline on each file with the size
// hints (retrying on the size errors), for the ASan/UBSan run. Prints a count.
#include <stdio.h>
#include <stdlib.h>
#include "md.h"
static unsigned char *slurp(const char *p, size_t *n) {
  FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(2); }
  fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
  unsigned char *b = malloc(len ? len : 1); *n = fread(b, 1, len, f); fclose(f); return b;
}
int main(int argc, char **argv) {
  unsigned flags = (unsigned)atoi(argv[1]); int done = 0;
  for (int i = 2; i < argc; i++) {
    size_t n; unsigned char *src = slurp(argv[i], &n);
    for (int mode = 0; mode < 2; mode++) {
      size_t wsn = clever_md_ws_size(n), an = clever_md_arena_size(n), on = n + 64;
      for (int tries = 0;; tries++) {
        if (tries > 30) { fprintf(stderr, "%s: no convergence\n", argv[i]); return 1; }
        uint32_t *ws = malloc(wsn * 4); unsigned char *arena = malloc(an), *out = malloc(on);
        uint64_t r = mode ? clever_md_outline(src, n, out, on, arena, an, ws, wsn, flags)
                          : clever_md_to_html(src, n, out, on, arena, an, ws, wsn, flags);
        uint64_t e = clever_md_is_error(r) ? clever_md_error_code(r) : 0;
        uint64_t need = e == 1 ? clever_md_needed(ws, wsn) : 0;
        free(ws); free(arena); free(out);
        if (!e) break;
        if (e == 1) on = need; else if (e == 2) wsn *= 2; else if (e == 3) an *= 2;
        else { fprintf(stderr, "%s: error %llu\n", argv[i], (unsigned long long)e); return 1; }
      }
    }
    free(src); done++;
  }
  printf("runall: %d files, flags %u: ok\n", done, flags);
  return 0;
}
