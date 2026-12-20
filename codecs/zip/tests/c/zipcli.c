// A command-line front end of the C build, for the differential tests (tests/diff.py) and
// the fuzzer. Not part of the library.
//
//   zipcli zip OUT.zip LEVEL [-z64] NAME=FILE...   an archive of the files (NAME as stored)
//   zipcli list IN.zip                             one line per entry: kind usize crc32 method name
//   zipcli unzip IN.zip DIR                        extract every entry below DIR
//   zipcli cat IN.zip                              every entry's bytes, in order, to stdout
//   zipcli gzip IN OUT LEVEL [NAME [COMMENT [HCRC]]]
//   zipcli gunzip IN OUT
//   zipcli many OUT.zip N                          N tiny entries m/00000.txt.. holding "i\n"
//   zipcli fuzz SEED N FILE...                     mutate the archives and read them back
//   zipcli fuzzgz SEED N FILE...                   the same for gzip files
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "clever_zip.h"

static uint8_t *slurp(const char *path, size_t *n) {
  FILE *f = fopen(path, "rb");
  if (!f) { perror(path); exit(2); }
  fseek(f, 0, SEEK_END);
  long sz = ftell(f);
  fseek(f, 0, SEEK_SET);
  uint8_t *b = malloc(sz ? sz : 1);
  if (sz && fread(b, 1, sz, f) != (size_t)sz) { perror(path); exit(2); }
  fclose(f);
  *n = sz;
  return b;
}

static void spit(const char *path, const uint8_t *b, size_t n) {
  FILE *f = fopen(path, "wb");
  if (!f) { perror(path); exit(2); }
  if (n && fwrite(b, 1, n, f) != n) { perror(path); exit(2); }
  fclose(f);
}

static uint64_t rd64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }

static int fail(const char *what, uint64_t r) {
  fprintf(stderr, "%s: error %llu\n", what, (unsigned long long)clever_zip_error_code(r));
  return 1;
}

static int cmd_many(const char *out, long n) {
  size_t total = clever_zip_end_bound(0) + n * (clever_zip_entry_bound(16, 11) + clever_zip_central_bound(11));
  uint8_t *dst = malloc(total), *infos = malloc(128 * n), *ws = malloc(clever_zip_deflate_ws_size());
  uint64_t off = 0;
  for (long i = 0; i < n; i++) {
    char name[32], body[32];
    snprintf(name, sizeof name, "m/%05ld.txt", i);
    int bl = snprintf(body, sizeof body, "%ld\n", i);
    uint64_t r = clever_zip_write_entry(dst + off, total - off, (uint8_t *)body, bl, (uint8_t *)name, strlen(name), 6,
                                        0x21000000u, off, 0, infos + 128 * i, 128, ws, clever_zip_deflate_ws_size());
    if (clever_zip_is_error(r)) return fail("many", r);
    off += r;
  }
  uint64_t cd = off;
  for (long i = 0; i < n; i++) {
    char name[32];
    snprintf(name, sizeof name, "m/%05ld.txt", i);
    uint64_t r = clever_zip_write_central(dst + off, total - off, (uint8_t *)name, strlen(name), infos + 128 * i, 128);
    if (clever_zip_is_error(r)) return fail("central", r);
    off += r;
  }
  uint64_t r = clever_zip_write_end(dst + off, total - off, n, cd, off - cd, (const uint8_t *)"", 0);
  if (clever_zip_is_error(r)) return fail("end", r);
  spit(out, dst, off + r);
  return 0;
}

static int cmd_zip(int argc, char **argv) {
  const char *out = argv[2];
  int level = atoi(argv[3]);
  int first = 4;
  int nfiles = argc - first;
  size_t total = 0;
  uint8_t **data = calloc(nfiles, sizeof *data);
  size_t *sizes = calloc(nfiles, sizeof *sizes);
  char **names = calloc(nfiles, sizeof *names);
  for (int i = 0; i < nfiles; i++) {
    char *arg = argv[first + i];
    char *eq = strchr(arg, '=');
    if (!eq) { fprintf(stderr, "NAME=FILE\n"); return 2; }
    *eq = 0;
    names[i] = arg;
    if (eq[1]) data[i] = slurp(eq + 1, &sizes[i]); else { data[i] = malloc(1); sizes[i] = 0; }
    total += clever_zip_entry_bound(sizes[i], strlen(arg)) + clever_zip_central_bound(strlen(arg));
  }
  total += clever_zip_end_bound(0);
  uint8_t *dst = malloc(total);
  uint64_t wsn = clever_zip_deflate_ws_size();
  uint8_t *ws = malloc(wsn);
  uint64_t isz = clever_zip_info_size();
  uint8_t *infos = malloc(isz * (nfiles ? nfiles : 1));
  uint64_t off = 0;
  uint32_t dos = clever_zip_dos_pack(2024, 5, 17, 13, 45, 30);
  for (int i = 0; i < nfiles; i++) {
    uint64_t r = clever_zip_write_entry(dst + off, total - off, data[i], sizes[i], (const uint8_t *)names[i],
                                        strlen(names[i]), level, dos, off, 0, infos + i * isz, isz, ws, wsn);
    if (clever_zip_is_error(r)) return fail(names[i], r);
    off += r;
  }
  uint64_t cd = off;
  for (int i = 0; i < nfiles; i++) {
    uint64_t r = clever_zip_write_central(dst + off, total - off, (const uint8_t *)names[i], strlen(names[i]),
                                          infos + i * isz, isz);
    if (clever_zip_is_error(r)) return fail("central", r);
    off += r;
  }
  uint64_t r = clever_zip_write_end(dst + off, total - off, nfiles, cd, off - cd, (const uint8_t *)"", 0);
  if (clever_zip_is_error(r)) return fail("end", r);
  off += r;
  spit(out, dst, off);
  return 0;
}

typedef int (*entry_fn)(const uint8_t *src, const uint8_t *info, const uint8_t *out, uint64_t n, void *ctx);

// Reads every entry; calls fn with each. 0, or 1 on a library error (printed unless quiet).
static int walk(const uint8_t *src, size_t n, uint32_t flags, entry_fn fn, void *ctx, int quiet) {
  uint8_t st[64], info[128];
  uint64_t count = clever_zip_open(src, n, st, sizeof st);
  if (clever_zip_is_error(count)) { if (!quiet) fail("open", count); return 1; }
  uint64_t pos = clever_zip_first(st, sizeof st);
  uint64_t wsn = clever_zip_inflate_ws_size();
  uint8_t *ws = malloc(wsn);
  for (uint64_t i = 0; i < count; i++) {
    uint64_t r = clever_zip_next(src, n, st, sizeof st, pos, flags, info, sizeof info);
    if (clever_zip_is_error(r)) { if (!quiet) fail("next", r); free(ws); return 1; }
    pos = r;
    uint64_t us = rd64(info + 56);
    if (us > (1ull << 32)) { if (!quiet) fprintf(stderr, "entry too large for this tool\n"); free(ws); return 1; }
    uint8_t *out = malloc(us + 1);
    uint64_t e = clever_zip_extract(out, us, src, n, info, sizeof info, ws, wsn);
    if (clever_zip_is_error(e)) { if (!quiet) fail("extract", e); free(out); free(ws); return 1; }
    int k = fn(src, info, out, e, ctx);
    free(out);
    if (k) { free(ws); return k; }
  }
  free(ws);
  return 0;
}

static int list_fn(const uint8_t *src, const uint8_t *info, const uint8_t *out, uint64_t n, void *ctx) {
  (void)out; (void)ctx;
  printf("%llu %llu %08llx %llu %.*s\n", (unsigned long long)rd64(info + 96), (unsigned long long)n,
         (unsigned long long)rd64(info + 40), (unsigned long long)rd64(info + 24), (int)rd64(info + 16),
         (const char *)src + rd64(info + 8));
  return 0;
}

static void mkdirs(char *path) {
  for (char *p = path + 1; *p; p++) {
    if (*p == '/') { *p = 0; mkdir(path, 0755); *p = '/'; }
  }
}

static int unzip_fn(const uint8_t *src, const uint8_t *info, const uint8_t *out, uint64_t n, void *ctx) {
  const char *dir = ctx;
  char path[8192];
  int len = snprintf(path, sizeof path, "%s/%.*s", dir, (int)rd64(info + 16), (const char *)src + rd64(info + 8));
  if (len <= 0 || len >= (int)sizeof path) return 1;
  mkdirs(path);
  if (rd64(info + 96) == 1) { mkdir(path, 0755); return 0; }
  spit(path, out, n);
  return 0;
}

static int cat_fn(const uint8_t *src, const uint8_t *info, const uint8_t *out, uint64_t n, void *ctx) {
  (void)src; (void)info; (void)ctx;
  fwrite(out, 1, n, stdout);
  return 0;
}

static uint64_t rng;
static uint64_t next_rand(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }

static int noop_fn(const uint8_t *src, const uint8_t *info, const uint8_t *out, uint64_t n, void *ctx) {
  (void)src; (void)ctx;
  // the reader's promises: the entry's size and CRC are what it said
  if (n != rd64(info + 56)) { fprintf(stderr, "size promise broken\n"); abort(); }
  if (clever_zip_crc32(0, out, n) != (uint32_t)rd64(info + 40)) { fprintf(stderr, "crc promise broken\n"); abort(); }
  // the path rule held
  if (clever_zip_path_check(src + rd64(info + 8), rd64(info + 16)) != 0) { fprintf(stderr, "path promise broken\n"); abort(); }
  return 0;
}

static void mutate(uint8_t *b, size_t n) {
  if (!n) return;
  int k = 1 + next_rand() % 6;
  for (int j = 0; j < k; j++) {
    size_t at = next_rand() % n;
    switch (next_rand() % 6) {
      case 0: b[at] ^= 1u << (next_rand() % 8); break;
      case 1: b[at] = next_rand(); break;
      case 2: b[at] = 0xff; break;
      case 3: b[at] = 0; break;
      case 4: if (at + 4 <= n) { uint32_t v = 0xffffffffu; memcpy(b + at, &v, 4); } break;
      default: if (at + 2 <= n) { uint16_t v = next_rand(); memcpy(b + at, &v, 2); } break;
    }
  }
}

static int cmd_fuzz(int argc, char **argv, int gz) {
  rng = strtoull(argv[2], 0, 10) * 2654435761u + 1;
  long iters = atol(argv[3]);
  int nf = argc - 4;
  long ok = 0, rejected = 0;
  uint64_t wsn = clever_zip_inflate_ws_size();
  uint8_t *ws = malloc(wsn);
  for (long it = 0; it < iters; it++) {
    size_t n;
    uint8_t *b = slurp(argv[4 + it % nf], &n);
    size_t m = n;
    if (next_rand() % 8 == 0 && n > 1) m = next_rand() % n;     // truncate
    uint8_t *c = malloc(m ? m : 1);
    memcpy(c, b, m);
    mutate(c, m);
    if (gz) {
      size_t cap = 1 << 22;
      uint8_t *out = malloc(cap);
      uint64_t r = clever_gunzip(out, cap, c, m, ws, wsn);
      if (clever_zip_is_error(r)) rejected++; else ok++;
      free(out);
    } else {
      if (walk(c, m, 0, noop_fn, 0, 1)) rejected++; else ok++;
    }
    free(c);
    free(b);
  }
  free(ws);
  printf("fuzz: %ld runs, %ld read back, %ld rejected, no crash\n", iters, ok, rejected);
  return 0;
}

int main(int argc, char **argv) {
  if (argc < 3) { fprintf(stderr, "usage: see the source\n"); return 2; }
  const char *cmd = argv[1];
  if (!strcmp(cmd, "zip") && argc >= 4) return cmd_zip(argc, argv);
  if (!strcmp(cmd, "many") && argc >= 4) return cmd_many(argv[2], atol(argv[3]));
  if (!strcmp(cmd, "fuzz") && argc >= 5) return cmd_fuzz(argc, argv, 0);
  if (!strcmp(cmd, "fuzzgz") && argc >= 5) return cmd_fuzz(argc, argv, 1);
  size_t n;
  uint8_t *src = slurp(argv[2], &n);
  if (!strcmp(cmd, "list")) return walk(src, n, 0, list_fn, 0, 0);
  if (!strcmp(cmd, "cat")) return walk(src, n, 0, cat_fn, 0, 0);
  if (!strcmp(cmd, "unzip") && argc >= 4) { mkdir(argv[3], 0755); return walk(src, n, 0, unzip_fn, argv[3], 0); }
  if (!strcmp(cmd, "gzip") && argc >= 5) {
    const char *name = argc > 5 ? argv[5] : "", *comment = argc > 6 ? argv[6] : "";
    uint32_t flags = (argc > 7 ? 1u : 0u) | (3u << 8);
    uint64_t cap = clever_gzip_bound(n, strlen(name), strlen(comment));
    uint8_t *dst = malloc(cap);
    uint64_t wsn = clever_zip_deflate_ws_size();
    uint8_t *ws = malloc(wsn);
    uint64_t r = clever_gzip_compress(dst, cap, src, n, atoi(argv[4]), 1700000000u, (const uint8_t *)name, strlen(name),
                                      (const uint8_t *)comment, strlen(comment), flags, ws, wsn);
    if (clever_zip_is_error(r)) return fail("gzip", r);
    spit(argv[3], dst, r);
    return 0;
  }
  if (!strcmp(cmd, "gunzip") && argc >= 4) {
    uint64_t wsn = clever_zip_inflate_ws_size();
    uint8_t *ws = malloc(wsn);
    // grow until the members fit
    for (uint64_t cap = n * 4 + 1024;; cap *= 2) {
      uint8_t *dst = malloc(cap);
      uint64_t r = clever_gunzip(dst, cap, src, n, ws, wsn);
      if (!clever_zip_is_error(r)) { spit(argv[3], dst, r); return 0; }
      free(dst);
      if (clever_zip_error_code(r) != 1 || cap > (1ull << 34)) return fail("gunzip", r);
    }
  }
  fprintf(stderr, "unknown command\n");
  return 2;
}
