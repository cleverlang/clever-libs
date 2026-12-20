// yyjson for bench/wasm: read (immutable DOM) and write, using preallocated pool
// allocators (matching native bench/c/bench.cpp so no malloc/free runs in the timed loop).
#include "yyjson.h"
#include <stdlib.h>

static void *rpool = NULL;
static size_t rpool_sz = 0;
static void *wpool = NULL;
static size_t wpool_sz = 0;

static int ensure_pools(size_t n) {
  size_t need_r = yyjson_read_max_memory_usage(n, 0) + 4096;
  if (need_r > rpool_sz) {
    free(rpool);
    rpool = malloc(need_r);
    if (!rpool) { rpool_sz = 0; return 0; }
    rpool_sz = need_r;
  }
  size_t need_w = 4 * n + 8192;
  if (need_w > wpool_sz) {
    free(wpool);
    wpool = malloc(need_w);
    if (!wpool) { wpool_sz = 0; return 0; }
    wpool_sz = need_w;
  }
  return 1;
}

unsigned char *yy_alloc(size_t n) { return malloc(n); }

size_t yy_read(const char *p, size_t n) {
  if (!ensure_pools(n)) return 0;
  yyjson_alc alc;
  yyjson_alc_pool_init(&alc, rpool, rpool_sz);
  yyjson_doc *d = yyjson_read_opts((char *)p, n, 0, &alc, NULL);
  return d ? yyjson_doc_get_read_size(d) : 0;
}

size_t yy_roundtrip(const char *p, size_t n) {
  if (!ensure_pools(n)) return 0;
  yyjson_alc alc, walc;
  yyjson_alc_pool_init(&alc, rpool, rpool_sz);
  yyjson_doc *d = yyjson_read_opts((char *)p, n, 0, &alc, NULL);
  if (!d) return 0;
  yyjson_alc_pool_init(&walc, wpool, wpool_sz);
  size_t len = 0;
  char *o = yyjson_write_opts(d, 0, &walc, &len, NULL);
  return o ? len : 0;
}
