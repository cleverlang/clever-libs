/* Inputs for the wasm checks, and native Clever's results on them (tests/wasm/wcheck.mjs
 * computes the same result bytes with each wasm module and compares):
 *
 *   replay gen SEED N INPUTS.bin SEEDFILE...   N inputs: mutations of the seeds (heads,
 *                                              chunked bodies), HPACK blocks Clever encoded
 *                                              (some mutated) and header lists to encode
 *   replay run INPUTS.bin RESULTS.bin          native Clever's result bytes for each
 *
 * An input record: u8 kind, u8 0, u16 0, u32 aux, u32 len, the bytes. Kinds: 0 request,
 * 1 response, 2 field section, 3 chunked body (aux: a split offset), 4 HPACK block to decode
 * (aux: flags), 5 header list to encode ("name\0value\0" pairs; aux: flags). A result
 * record: u32 len, then (little-endian):
 *   heads:   u64 r; if r is not a failure: info[0..16), then 4 u32 per field
 *   chunked: one call, then the body split at aux in two calls: u64 r, st[2], st[3] after each
 *            call, then the bytes written (one call's, then the split's)
 *   decode:  u64 r; if not an error: 4 u32 per field, then out up to the last value's end
 *   encode:  u64 r; if not an error: the block */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "clever_http.h"

static uint64_t rng;
static uint64_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }
static size_t rn(size_t n) { return n ? (size_t)(rnd() % n) : 0; }

static uint8_t *seeds[4096]; static size_t seedn[4096]; static int seedkind[4096]; static int nseeds;
static size_t unescape(const char *s, uint8_t *out) {
  size_t n = 0;
  while (*s) {
    if (*s == '\\' && s[1]) {
      s++;
      if (*s == 'r') { out[n++] = '\r'; s++; } else if (*s == 'n') { out[n++] = '\n'; s++; }
      else if (*s == 't') { out[n++] = '\t'; s++; }
      else if (*s == 'x') { unsigned v; sscanf(s + 1, "%2x", &v); out[n++] = (uint8_t)v; s += 3; }
      else out[n++] = (uint8_t)*s++;
    } else out[n++] = (uint8_t)*s++;
  }
  return n;
}
static void load_seeds(const char *path) {
  FILE *f = fopen(path, "r");
  if (!f) return;
  int chunked = strstr(path, "chunked") != NULL;
  static char spec[4096], line[1 << 16]; static uint8_t buf[1 << 16];
  while (fgets(spec, sizeof spec, f)) {
    if (spec[0] == '#' || spec[0] == '\n') continue;
    if (!fgets(line, sizeof line, f)) break;
    line[strcspn(line, "\n")] = 0;
    size_t n = unescape(line, buf);
    if (nseeds >= 4096) break;
    seeds[nseeds] = malloc(n + 1); memcpy(seeds[nseeds], buf, n); seedn[nseeds] = n;
    seedkind[nseeds++] = chunked ? 3 : !strncmp(spec, "response", 8) ? 1 : !strncmp(spec, "fields", 6) ? 2 : 0;
  }
  fclose(f);
}
static size_t mutate(uint8_t *b, size_t n, size_t cap) {
  static const char *sn[] = {"\r\n", "\n", "\r", " ", "\t", ":", ",", ";", "\"", "\x00", "\x80", "\x7f", "chunked", "0\r\n\r\n", "Content-Length: 5\r\n"};
  int rounds = (int)rn(4);
  for (int r = 0; r < rounds; r++) {
    switch (rn(5)) {
      case 0: if (n) b[rn(n)] ^= (uint8_t)(1u << rn(8)); break;
      case 1: if (n) b[rn(n)] = (uint8_t)rnd(); break;
      case 2: { const char *s = sn[rn(sizeof sn / sizeof *sn)]; size_t l = strlen(s); if (!l) l = 1; if (n + l > cap) break;
                size_t at = rn(n + 1); memmove(b + at + l, b + at, n - at); memcpy(b + at, s, l); n += l; break; }
      case 3: if (n) { size_t at = rn(n), l = 1 + rn(6); if (l > n - at) l = n - at; memmove(b + at, b + at + l, n - at - l); n -= l; } break;
      case 4: if (n) n = rn(n + 1); break;
    }
  }
  return n;
}

static const char *NAMES[] = {":method", ":path", ":scheme", ":authority", ":status", "accept", "accept-encoding", "cookie",
  "user-agent", "content-length", "x-request-id", "authorization", "set-cookie", "te", "x-a", "Upper"};
static const char *VALUES[] = {"GET", "/", "/index.html", "https", "200", "gzip, deflate", "a=b; c=d", "0", "12345", "trailers",
  "Mozilla/5.0 (X11; Linux x86_64)", " padded ", "with\r\ncrlf", "\"x\""};
static size_t random_list(uint8_t *out) {
  int count = 1 + (int)rn(16);
  size_t n = 0;
  for (int i = 0; i < count; i++) {
    const char *nm = NAMES[rn(sizeof NAMES / sizeof *NAMES)];
    size_t a = strlen(nm); memcpy(out + n, nm, a); n += a; out[n++] = 0;
    if (rn(4) == 0) { size_t l = rn(40); for (size_t k = 0; k < l; k++) { uint8_t c = (uint8_t)(rn(3) ? 32 + rn(95) : rnd()); out[n++] = c ? c : 'z'; } }
    else { const char *v = VALUES[rn(sizeof VALUES / sizeof *VALUES)]; size_t b = strlen(v); memcpy(out + n, v, b); n += b; }
    out[n++] = 0;
  }
  return n;
}
/* "name\0value\0" pairs to spans; returns the count */
static int spans_of(const uint8_t *b, size_t n, uint32_t *sp) {
  int c = 0; size_t i = 0;
  while (i < n && c < 64) {
    size_t a = i; while (i < n && b[i]) i++;
    size_t na = i - a; i++;
    size_t v = i; while (i < n && b[i]) i++;
    size_t vl = i - v; i++;
    sp[4 * c] = (uint32_t)a; sp[4 * c + 1] = (uint32_t)na; sp[4 * c + 2] = (uint32_t)v; sp[4 * c + 3] = (uint32_t)vl; c++;
  }
  return c;
}

static void put(FILE *f, int kind, uint32_t aux, const uint8_t *b, size_t n) {
  uint8_t k[4] = {(uint8_t)kind, 0, 0, 0};
  uint32_t a = aux, l = (uint32_t)n;
  fwrite(k, 1, 4, f); fwrite(&a, 4, 1, f); fwrite(&l, 4, 1, f); fwrite(b, 1, n, f);
}

static uint8_t res[1 << 20]; static size_t rl;
static void r8(uint64_t x) { memcpy(res + rl, &x, 8); rl += 8; }
static void r4(uint32_t x) { memcpy(res + rl, &x, 4); rl += 4; }
static void rb(const uint8_t *b, size_t n) { memcpy(res + rl, b, n); rl += n; }
static int fail(uint64_t r) { return r >= 0xFFFFFFFFFFFFFF01ull; }

static uint8_t *ctx; static uint64_t ctxn;

static void result(int kind, uint32_t aux, const uint8_t *b, size_t n) {
  rl = 0;
  if (kind <= 2) {
    uint64_t info[16]; uint32_t h[4 * 64];
    uint64_t r = kind == 0 ? clever_http_parse_request(b, n, info, 16, h, 4 * 64)
               : kind == 1 ? clever_http_parse_response(b, n, info, 16, h, 4 * 64) : clever_http_parse_headers(b, n, info, 16, h, 4 * 64);
    r8(r);
    if (!fail(r)) { for (int i = 0; i < 16; i++) r8(info[i]); for (uint64_t i = 0; i < 4 * info[6]; i++) r4(h[i]); }
  } else if (kind == 3) {
    static uint8_t d[1 << 16];
    uint64_t st[8];
    clever_http_chunked_init(st, 8);
    uint64_t r = clever_http_chunked_decode(st, 8, b, n, d, sizeof d);
    r8(r); r8(st[2]); r8(st[3]);
    size_t one = fail(r) ? 0 : st[2];
    size_t cut = aux <= n ? aux : n;
    clever_http_chunked_init(st, 8);
    static uint8_t e[1 << 16];
    uint64_t r1 = clever_http_chunked_decode(st, 8, b, cut, e, sizeof e);
    r8(r1); r8(st[2]); r8(st[3]);
    size_t got = fail(r1) ? 0 : st[2];
    uint64_t r2 = 0;
    if (!fail(r1) && !st[3]) {
      r2 = clever_http_chunked_decode(st, 8, b + cut, n - cut, e + got, sizeof e - got);
      if (!fail(r2)) got += st[2];
    }
    r8(r2); r8(st[2]); r8(st[3]);
    rb(d, one); rb(e, got);
  } else if (kind == 4) {
    static uint8_t out[1 << 16]; uint32_t h[4 * 64];
    clever_hpack_init(ctx, ctxn, 4096);
    uint64_t r = clever_hpack_decode(ctx, ctxn, b, n, out, sizeof out, h, 4 * 64, aux);
    r8(r);
    if (!fail(r)) {
      size_t end = 0;
      for (uint64_t i = 0; i < r; i++) { for (int k = 0; k < 4; k++) r4(h[4 * i + k]); if (h[4 * i + 2] + h[4 * i + 3] > end) end = h[4 * i + 2] + h[4 * i + 3]; }
      rb(out, end);
    }
  } else {
    static uint8_t out[1 << 16]; uint32_t sp[4 * 64];
    int c = spans_of(b, n, sp);
    clever_hpack_init(ctx, ctxn, 4096);
    uint64_t r = clever_hpack_encode(ctx, ctxn, b, n, sp, 4 * (uint64_t)c, (uint64_t)c, out, sizeof out, aux);
    r8(r);
    if (!fail(r)) rb(out, (size_t)r);
  }
}

int main(int argc, char **argv) {
  ctxn = clever_hpack_ctx_size(4096); ctx = malloc(ctxn);
  if (argc >= 5 && !strcmp(argv[1], "gen")) {
    rng = strtoull(argv[2], 0, 10) * 0x9E3779B97F4A7C15ull | 1;
    long count = strtol(argv[3], 0, 10);
    FILE *f = fopen(argv[4], "wb");
    for (int a = 5; a < argc; a++) load_seeds(argv[a]);
    static uint8_t buf[1 << 16], blk[1 << 16];
    for (long i = 0; i < count; i++) {
      int which = (int)rn(10);
      if (which < 6 && nseeds) {
        int s = (int)rn((size_t)nseeds);
        memcpy(buf, seeds[s], seedn[s]);
        size_t n = mutate(buf, seedn[s], 8192);
        put(f, seedkind[s], (uint32_t)rn(n + 1), buf, n);
      } else if (which < 8) {
        size_t n = random_list(buf);
        uint32_t sp[4 * 64];
        int c = spans_of(buf, n, sp);
        uint32_t fl = (uint32_t)(rn(3) | (rn(3) << 2));
        clever_hpack_init(ctx, ctxn, 4096);
        uint64_t r = clever_hpack_encode(ctx, ctxn, buf, n, sp, 4 * (uint64_t)c, (uint64_t)c, blk, sizeof blk, fl);
        size_t bn = fail(r) ? 0 : (size_t)r;
        if (rn(2)) bn = mutate(blk, bn, sizeof blk);
        put(f, 4, (uint32_t)rn(2), blk, bn);
      } else {
        size_t n = random_list(buf);
        put(f, 5, (uint32_t)(rn(3) | (rn(3) << 2)), buf, n);
      }
    }
    fclose(f);
    return 0;
  }
  if (argc >= 4 && !strcmp(argv[1], "run")) {
    FILE *in = fopen(argv[2], "rb"), *out = fopen(argv[3], "wb");
    if (!in || !out) return 2;
    static uint8_t b[1 << 16];
    uint8_t k[4]; uint32_t aux, len;
    long count = 0;
    while (fread(k, 1, 4, in) == 4 && fread(&aux, 4, 1, in) == 1 && fread(&len, 4, 1, in) == 1) {
      if (fread(b, 1, len, in) != len) break;
      result(k[0], aux, b, len);
      uint32_t l = (uint32_t)rl;
      fwrite(&l, 4, 1, out); fwrite(res, 1, rl, out);
      count++;
    }
    fclose(in); fclose(out);
    printf("replay: %ld results\n", count);
    return 0;
  }
  fprintf(stderr, "usage: replay gen SEED N INPUTS.bin SEEDFILE... | replay run INPUTS.bin RESULTS.bin\n");
  return 2;
}
