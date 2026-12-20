// mdcat [flags] < in.md > out.html: clever_md_to_html on stdin (retrying with larger buffers)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "md.h"
int main(int argc, char **argv) {
  unsigned flags = argc > 1 ? (unsigned)atoi(argv[1]) : 0;
  int outline = argc > 2 && !strcmp(argv[2], "outline");
  size_t cap = 1 << 20, n = 0; unsigned char *src = malloc(cap);
  for (;;) { size_t r = fread(src + n, 1, cap - n, stdin); n += r; if (r == 0) break; if (n == cap) src = realloc(src, cap *= 2); }
  size_t wsn = clever_md_ws_size(n), an = clever_md_arena_size(n), on = n * 2 + 1024;
  for (int tries = 0; tries < 20; tries++) {
    uint32_t *ws = malloc(wsn * 4); unsigned char *arena = malloc(an), *out = malloc(on);
    uint64_t r = outline ? clever_md_outline(src, n, out, on, arena, an, ws, wsn, flags)
                         : clever_md_to_html(src, n, out, on, arena, an, ws, wsn, flags);
    if (!clever_md_is_error(r)) { fwrite(out, 1, r, stdout); return 0; }
    uint64_t e = clever_md_error_code(r);
    if (e == 1) on = clever_md_needed(ws, wsn) + 16; else if (e == 2) wsn *= 2; else if (e == 3) an *= 2;
    else { fprintf(stderr, "error %llu\n", (unsigned long long)e); return 1; }
    free(ws); free(arena); free(out);
  }
  return 1;
}
