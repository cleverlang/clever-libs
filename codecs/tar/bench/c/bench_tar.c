/*
 * bench/c/bench_tar.c — Paired alternating head-to-head native benchmarks:
 *   clever-tar (strict OCI confinement + SIMD checksum + 0 heap alloc)
 *   vs libarchive 3.8.11 (tar-only reader/writer, in-memory)
 *   vs Rust tar 0.4.46 (-C target-cpu=native, LTO, Cursor in-memory)
 *
 * Byte-exact metadata verification (entries, files, dirs, links, data bytes,
 * path bytes, and 64-bit FNV-1a digest over every entry's typeflag/mode/size/path/link)
 * is enforced BEFORE timing every workload.
 */
#include <archive.h>
#include <archive_entry.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "clever_tar.h"
#include "rust_tar.h"

static double now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec * 1e9 + (double)ts.tv_nsec;
}

static int cmp_double(const void *a, const void *b) {
  double da = *(const double *)a, db = *(const double *)b;
  return (da > db) - (da < db);
}

static double median(double *arr, int n) {
  double tmp[64];
  memcpy(tmp, arr, (size_t)n * sizeof(double));
  qsort(tmp, (size_t)n, sizeof(double), cmp_double);
  if (n & 1) return tmp[n / 2];
  return 0.5 * (tmp[n / 2 - 1] + tmp[n / 2]);
}

static inline uint64_t fnv_u64(uint64_t h, uint64_t v) {
  return (h ^ v) * 1099511628211ULL;
}
static inline uint64_t fnv_bytes(uint64_t h, const uint8_t *p, size_t n) {
  for (size_t i = 0; i < n; i++) h = (h ^ (uint64_t)p[i]) * 1099511628211ULL;
  return h;
}

typedef struct {
  uint64_t entries, files, dirs, links, data_bytes, path_bytes, digest;
} bench_stats;

static int run_clever_scan(const uint8_t *buf, size_t len, uint8_t *scratch, size_t scratch_len, bench_stats *out) {
  uint64_t st[8];
  uint64_t r = clever_tar_scan_all(buf, (uint64_t)len, CLEVER_TAR_F_STRICT, st, 8, scratch, (uint64_t)scratch_len);
  if (clever_tar_is_error(r)) return -(int)clever_tar_error_code(r);
  out->entries = st[CLEVER_TAR_S_ENTRIES];
  out->files = st[CLEVER_TAR_S_FILES];
  out->dirs = st[CLEVER_TAR_S_DIRS];
  out->links = st[CLEVER_TAR_S_LINKS];
  out->data_bytes = st[CLEVER_TAR_S_DATA_BYTES];
  out->path_bytes = st[CLEVER_TAR_S_PATH_BYTES];
  out->digest = st[CLEVER_TAR_S_DIGEST];
  return 0;
}

static int run_clever_stream(const uint8_t *buf, size_t len, uint8_t *scratch, size_t scratch_len, bench_stats *out) {
  uint64_t st[24], en[16];
  clever_tar_reader_init(st, 24, CLEVER_TAR_F_STRICT);
  bench_stats s = {0, 0, 0, 0, 0, 0, 14695981039346656037ULL};
  uint64_t r;
  while ((r = clever_tar_next(st, 24, buf, (uint64_t)len, en, 16, scratch, (uint64_t)scratch_len)) == 1) {
    uint64_t tf = en[CLEVER_TAR_E_TYPEFLAG];
    if (tf == 0) tf = '0';
    s.entries++;
    if (tf == '0' || tf == '7') s.files++;
    else if (tf == '5') s.dirs++;
    else if (tf == '1' || tf == '2') s.links++;
    uint64_t sz = en[CLEVER_TAR_E_SIZE];
    uint64_t plen = en[CLEVER_TAR_E_PATH_LEN];
    uint64_t llen = en[CLEVER_TAR_E_LINK_LEN];
    const uint8_t *p = (en[CLEVER_TAR_E_FLAGS] & CLEVER_TAR_EF_PATH_IN_SCRATCH)
                       ? (scratch + en[CLEVER_TAR_E_PATH_OFF])
                       : (buf + en[CLEVER_TAR_E_PATH_OFF]);
    const uint8_t *l = buf + en[CLEVER_TAR_E_LINK_OFF];
    s.data_bytes += sz;
    s.path_bytes += plen;
    s.digest = fnv_u64(s.digest, tf);
    s.digest = fnv_u64(s.digest, en[CLEVER_TAR_E_MODE] & 0xFFFULL);
    s.digest = fnv_u64(s.digest, sz);
    s.digest = fnv_u64(s.digest, plen);
    s.digest = fnv_bytes(s.digest, p, (size_t)plen);
    s.digest = fnv_u64(s.digest, llen);
    if (llen) s.digest = fnv_bytes(s.digest, l, (size_t)llen);
  }
  if (r != 0) return -(int)clever_tar_error_code(r);
  *out = s;
  return 0;
}

static int run_libarchive_scan(const uint8_t *buf, size_t len, bench_stats *out) {
  struct archive *a = archive_read_new();
  archive_read_support_format_tar(a);
  if (archive_read_open_memory(a, buf, len) != ARCHIVE_OK) {
    archive_read_free(a);
    return -1;
  }
  struct archive_entry *ae = NULL;
  bench_stats s = {0, 0, 0, 0, 0, 0, 14695981039346656037ULL};
  int r;
  while ((r = archive_read_next_header(a, &ae)) == ARCHIVE_OK) {
    const char *path = archive_entry_pathname(ae);
    const char *hl = archive_entry_hardlink(ae);
    const char *sl = archive_entry_symlink(ae);
    const char *link = hl ? hl : sl;
    mode_t ft = archive_entry_filetype(ae);
    uint64_t tf = '0';
    if (hl) tf = '1';
    else if (ft == AE_IFLNK) tf = '2';
    else if (ft == AE_IFCHR) tf = '3';
    else if (ft == AE_IFBLK) tf = '4';
    else if (ft == AE_IFDIR) tf = '5';
    else if (ft == AE_IFIFO) tf = '6';
    uint64_t mode = (uint64_t)(archive_entry_perm(ae) & 07777);
    uint64_t sz = (uint64_t)archive_entry_size(ae);
    size_t plen = path ? strlen(path) : 0;
    size_t llen = link ? strlen(link) : 0;
    s.entries++;
    if (tf == '0' || tf == '7') s.files++;
    else if (tf == '5') s.dirs++;
    else if (tf == '1' || tf == '2') s.links++;
    s.data_bytes += sz;
    s.path_bytes += plen;
    s.digest = fnv_u64(s.digest, tf);
    s.digest = fnv_u64(s.digest, mode);
    s.digest = fnv_u64(s.digest, sz);
    s.digest = fnv_u64(s.digest, plen);
    if (plen) s.digest = fnv_bytes(s.digest, (const uint8_t *)path, plen);
    s.digest = fnv_u64(s.digest, llen);
    if (llen) s.digest = fnv_bytes(s.digest, (const uint8_t *)link, llen);
    archive_read_data_skip(a);
  }
  archive_read_free(a);
  if (r != ARCHIVE_EOF) return -2;
  *out = s;
  return 0;
}

static int run_rust_scan(const uint8_t *buf, size_t len, bench_stats *out) {
  rust_tar_stats rs;
  int rc = rust_tar_scan(buf, len, &rs);
  if (rc != 0) return rc;
  out->entries = rs.entries;
  out->files = rs.files;
  out->dirs = rs.dirs;
  out->links = rs.links;
  out->data_bytes = rs.data_bytes;
  out->path_bytes = rs.path_bytes;
  out->digest = rs.digest;
  return 0;
}

static void assert_stats_eq(const char *label, const char *who, const bench_stats *a, const bench_stats *b) {
  if (a->entries != b->entries || a->files != b->files || a->dirs != b->dirs ||
      a->links != b->links || a->data_bytes != b->data_bytes ||
      a->path_bytes != b->path_bytes || a->digest != b->digest) {
    fprintf(stderr, "VERIFY MISMATCH [%s] vs %s: ent=%" PRIu64 "/%" PRIu64 " dig=%016" PRIx64 "/%016" PRIx64 "\n",
            label, who, a->entries, b->entries, a->digest, b->digest);
    exit(2);
  }
}

/* Build Corpus 1: 10,000 small files (typical container layer) */
static uint8_t *build_10k_small(size_t *out_len) {
  const size_t cap = 20 * 1024 * 1024;
  uint8_t *buf = calloc(1, cap);
  uint8_t payload[512];
  for (int i = 0; i < 512; i++) payload[i] = (uint8_t)(i * 13 + 7);
  uint64_t off = 0;
  uint64_t meta[8] = {'0', 0644, 0, 0, 1700000000, 0, 0, 0};
  for (int i = 0; i < 10000; i++) {
    char path[96];
    snprintf(path, sizeof(path), "usr/lib/node_modules/pkg-%02d/sub-%02d/file_%05d.js",
             i % 40, (i / 40) % 25, i);
    size_t sz = 64 + ((size_t)(i * 37) % 448);
    off = clever_tar_write_entry(buf, cap, off, (const uint8_t *)path, strlen(path),
                                 NULL, 0, payload, sz, meta, 8, CLEVER_TAR_F_STRICT);
    if (clever_tar_is_error(off)) { fprintf(stderr, "build 10k err %" PRIu64 "\n", clever_tar_error_code(off)); exit(1); }
  }
  off = clever_tar_write_finish(buf, cap, off);
  *out_len = (size_t)off;
  return buf;
}

/* Build Corpus 2: Mixed container repo tree (dirs, USTAR, USTAR prefix, PAX long paths, symlinks, hardlinks) */
static uint8_t *build_mixed_repo(size_t *out_len) {
  const size_t cap = 32 * 1024 * 1024;
  uint8_t *buf = calloc(1, cap);
  uint8_t payload[16384];
  for (size_t i = 0; i < sizeof(payload); i++) payload[i] = (uint8_t)((i * 29) ^ 0xA5);
  uint64_t off = 0;
  uint64_t meta[8] = {'0', 0644, 1000, 1000, 1700000000, 0, 0, 0};

  for (int i = 0; i < 3000; i++) {
    int kind = i % 10;
    if (kind == 0) {
      /* Directory */
      char path[96];
      snprintf(path, sizeof(path), "srv/app/mod_%03d/dir_%04d/", i % 50, i);
      meta[CLEVER_TAR_W_TYPEFLAG] = '5';
      meta[CLEVER_TAR_W_MODE] = 0755;
      meta[CLEVER_TAR_W_UID] = 1000;
      off = clever_tar_write_entry(buf, cap, off, (const uint8_t *)path, strlen(path),
                                   NULL, 0, NULL, 0, meta, 8, CLEVER_TAR_F_STRICT);
    } else if (kind == 1) {
      /* Confined relative symlink */
      char path[96], link[96];
      snprintf(path, sizeof(path), "srv/app/mod_%03d/bin/link_%04d", i % 50, i);
      snprintf(link, sizeof(link), "../lib/target_%04d.so", i);
      meta[CLEVER_TAR_W_TYPEFLAG] = '2';
      meta[CLEVER_TAR_W_MODE] = 0777;
      meta[CLEVER_TAR_W_UID] = 1000;
      off = clever_tar_write_entry(buf, cap, off, (const uint8_t *)path, strlen(path),
                                   (const uint8_t *)link, strlen(link), NULL, 0, meta, 8, CLEVER_TAR_F_STRICT);
    } else if (kind == 2) {
      /* Hardlink */
      char path[96], link[96];
      snprintf(path, sizeof(path), "srv/app/hardlinks/hl_%04d.dat", i);
      snprintf(link, sizeof(link), "srv/app/mod_%03d/src_%04d.c", i % 50, i - 1);
      meta[CLEVER_TAR_W_TYPEFLAG] = '1';
      meta[CLEVER_TAR_W_MODE] = 0644;
      meta[CLEVER_TAR_W_UID] = 1000;
      off = clever_tar_write_entry(buf, cap, off, (const uint8_t *)path, strlen(path),
                                   (const uint8_t *)link, strlen(link), NULL, 0, meta, 8, CLEVER_TAR_F_STRICT);
    } else if (kind == 3) {
      /* USTAR prefix-split path (~155 bytes) */
      char path[200];
      snprintf(path, sizeof(path),
               "var/lib/containers/storage/overlay/layer_0123456789abcdef_0123456789abcdef/"
               "diff/usr/share/doc/pkg_%03d/readme_ustar_prefix_%04d.md", i % 50, i);
      size_t sz = 512 + ((size_t)(i * 131) % 4096);
      meta[CLEVER_TAR_W_TYPEFLAG] = '0';
      meta[CLEVER_TAR_W_MODE] = 0644;
      meta[CLEVER_TAR_W_UID] = 1000;
      off = clever_tar_write_entry(buf, cap, off, (const uint8_t *)path, strlen(path),
                                   NULL, 0, payload, sz, meta, 8, CLEVER_TAR_F_STRICT);
    } else if (kind == 4) {
      /* PAX extended header (> 260 byte path + large UID) */
      char path[320];
      snprintf(path, sizeof(path),
               "opt/oci/layers/pax_extended_metadata_tree/deep_0123456789abcdef/"
               "nested_0123456789abcdef/segment_0123456789abcdef/sub_0123456789abcdef/"
               "component_0123456789abcdef/package_%03d/artifact_long_pax_name_%04d.json", i % 50, i);
      size_t sz = 256 + ((size_t)(i * 73) % 2048);
      meta[CLEVER_TAR_W_TYPEFLAG] = '0';
      meta[CLEVER_TAR_W_MODE] = 0600;
      meta[CLEVER_TAR_W_UID] = 3000000ULL + (uint64_t)i;
      off = clever_tar_write_entry(buf, cap, off, (const uint8_t *)path, strlen(path),
                                   NULL, 0, payload, sz, meta, 8, CLEVER_TAR_F_STRICT);
    } else {
      /* Standard USTAR file (0 B .. 16 KB) */
      char path[96];
      snprintf(path, sizeof(path), "srv/app/mod_%03d/src_%04d.c", i % 50, i);
      size_t sz = (kind == 5) ? 0 : (128 + ((size_t)(i * 997) % 12000));
      meta[CLEVER_TAR_W_TYPEFLAG] = '0';
      meta[CLEVER_TAR_W_MODE] = 0644;
      meta[CLEVER_TAR_W_UID] = 1000;
      off = clever_tar_write_entry(buf, cap, off, (const uint8_t *)path, strlen(path),
                                   NULL, 0, payload, sz, meta, 8, CLEVER_TAR_F_STRICT);
    }
    if (clever_tar_is_error(off)) { fprintf(stderr, "build mixed err %" PRIu64 " at i=%d\n", clever_tar_error_code(off), i); exit(1); }
  }
  off = clever_tar_write_finish(buf, cap, off);
  *out_len = (size_t)off;
  return buf;
}

/* Build Corpus 3: 64 large blobs x 1 MiB = 64 MiB archive */
static uint8_t *build_large_blobs(size_t *out_len) {
  const size_t blob_sz = 1024 * 1024;
  const int n = 64;
  const size_t cap = (size_t)n * (blob_sz + 512) + 4096;
  uint8_t *buf = calloc(1, cap);
  uint8_t *blob = malloc(blob_sz);
  for (size_t i = 0; i < blob_sz; i++) blob[i] = (uint8_t)((i * 17) ^ 0x3C);
  uint64_t off = 0;
  uint64_t meta[8] = {'0', 0644, 0, 0, 1700000000, 0, 0, 0};
  for (int i = 0; i < n; i++) {
    char path[64];
    snprintf(path, sizeof(path), "blobs/sha256/chunk_%03d.bin", i);
    off = clever_tar_write_entry(buf, cap, off, (const uint8_t *)path, strlen(path),
                                 NULL, 0, blob, blob_sz, meta, 8, CLEVER_TAR_F_STRICT);
    if (clever_tar_is_error(off)) exit(1);
  }
  off = clever_tar_write_finish(buf, cap, off);
  free(blob);
  *out_len = (size_t)off;
  return buf;
}

static void bench_read_workload(const char *name, const uint8_t *buf, size_t len, int iters, int rounds) {
  uint8_t scratch[4096];
  bench_stats s_clv, s_str, s_la, s_rs;
  if (run_clever_scan(buf, len, scratch, sizeof(scratch), &s_clv) != 0) { fprintf(stderr, "clv fail %s\n", name); exit(1); }
  if (run_clever_stream(buf, len, scratch, sizeof(scratch), &s_str) != 0) { fprintf(stderr, "str fail %s\n", name); exit(1); }
  if (run_libarchive_scan(buf, len, &s_la) != 0) { fprintf(stderr, "la fail %s\n", name); exit(1); }
  if (run_rust_scan(buf, len, &s_rs) != 0) { fprintf(stderr, "rs fail %s\n", name); exit(1); }
  assert_stats_eq(name, "clever_stream", &s_clv, &s_str);
  assert_stats_eq(name, "libarchive", &s_clv, &s_la);
  assert_stats_eq(name, "rust_tar", &s_clv, &s_rs);

  /* Warmup */
  for (int w = 0; w < 2; w++) {
    run_clever_scan(buf, len, scratch, sizeof(scratch), &s_clv);
    run_clever_stream(buf, len, scratch, sizeof(scratch), &s_str);
    run_libarchive_scan(buf, len, &s_la);
    run_rust_scan(buf, len, &s_rs);
  }

  double t_clv[64], t_str[64], t_la[64], t_rs[64];
  volatile uint64_t sink = 0;

  for (int r = 0; r < rounds; r++) {
    double t0;
    if ((r & 1) == 0) {
      t0 = now_ns();
      for (int i = 0; i < iters; i++) { run_clever_scan(buf, len, scratch, sizeof(scratch), &s_clv); sink ^= s_clv.digest; }
      t_clv[r] = (now_ns() - t0) / (double)iters;

      t0 = now_ns();
      for (int i = 0; i < iters; i++) { run_clever_stream(buf, len, scratch, sizeof(scratch), &s_str); sink ^= s_str.digest; }
      t_str[r] = (now_ns() - t0) / (double)iters;

      t0 = now_ns();
      for (int i = 0; i < iters; i++) { run_libarchive_scan(buf, len, &s_la); sink ^= s_la.digest; }
      t_la[r] = (now_ns() - t0) / (double)iters;

      t0 = now_ns();
      for (int i = 0; i < iters; i++) { run_rust_scan(buf, len, &s_rs); sink ^= s_rs.digest; }
      t_rs[r] = (now_ns() - t0) / (double)iters;
    } else {
      t0 = now_ns();
      for (int i = 0; i < iters; i++) { run_rust_scan(buf, len, &s_rs); sink ^= s_rs.digest; }
      t_rs[r] = (now_ns() - t0) / (double)iters;

      t0 = now_ns();
      for (int i = 0; i < iters; i++) { run_libarchive_scan(buf, len, &s_la); sink ^= s_la.digest; }
      t_la[r] = (now_ns() - t0) / (double)iters;

      t0 = now_ns();
      for (int i = 0; i < iters; i++) { run_clever_stream(buf, len, scratch, sizeof(scratch), &s_str); sink ^= s_str.digest; }
      t_str[r] = (now_ns() - t0) / (double)iters;

      t0 = now_ns();
      for (int i = 0; i < iters; i++) { run_clever_scan(buf, len, scratch, sizeof(scratch), &s_clv); sink ^= s_clv.digest; }
      t_clv[r] = (now_ns() - t0) / (double)iters;
    }
  }
  (void)sink;

  double mc = median(t_clv, rounds) / 1e3; /* us */
  double ms = median(t_str, rounds) / 1e3;
  double ml = median(t_la, rounds) / 1e3;
  double mr = median(t_rs, rounds) / 1e3;
  double mb = (double)len / (1024.0 * 1024.0);
  printf("%-18s | %6.1f MB | %5" PRIu64 " ent | %8.1f us | %8.1f us | %9.1f us | %8.1f us | %6.2fx / %5.2fx | %6.2fx / %5.2fx | dig=%016" PRIx64 "\n",
         name, mb, s_clv.entries, mc, ms, ml, mr, ml / mc, mr / mc, ml / ms, mr / ms, s_clv.digest);
}

static size_t write_libarchive_batch(const char *const *paths, const uint8_t *const *datas,
                                     const size_t *data_lens, const uint32_t *modes,
                                     size_t count, uint8_t *out, size_t cap) {
  struct archive *a = archive_write_new();
  archive_write_set_format_ustar(a);
  archive_write_set_bytes_per_block(a, 512);
  archive_write_set_bytes_in_last_block(a, 512);
  size_t used = 0;
  if (archive_write_open_memory(a, out, cap, &used) != ARCHIVE_OK) { archive_write_free(a); return 0; }
  struct archive_entry *ae = archive_entry_new();
  for (size_t i = 0; i < count; i++) {
    archive_entry_clear(ae);
    archive_entry_set_pathname(ae, paths[i]);
    archive_entry_set_filetype(ae, AE_IFREG);
    archive_entry_set_perm(ae, (mode_t)modes[i]);
    archive_entry_set_mtime(ae, 1700000000, 0);
    archive_entry_set_size(ae, (la_int64_t)data_lens[i]);
    archive_write_header(a, ae);
    if (data_lens[i] > 0) archive_write_data(a, datas[i], data_lens[i]);
  }
  archive_entry_free(ae);
  archive_write_close(a);
  archive_write_free(a);
  return used;
}

static void bench_write_workload(int rounds) {
  const size_t N = 5000;
  const size_t out_cap = 16 * 1024 * 1024;
  uint8_t *out_clv = malloc(out_cap);
  uint8_t *out_la = malloc(out_cap);
  uint8_t *out_rs = malloc(out_cap);
  uint8_t scratch[4096];

  char **paths = malloc(N * sizeof(char *));
  size_t *path_lens = malloc(N * sizeof(size_t));
  const uint8_t **datas = malloc(N * sizeof(uint8_t *));
  size_t *data_lens = malloc(N * sizeof(size_t));
  uint32_t *modes = malloc(N * sizeof(uint32_t));
  uint8_t payload[512];
  for (int i = 0; i < 512; i++) payload[i] = (uint8_t)(i * 19 + 3);

  for (size_t i = 0; i < N; i++) {
    paths[i] = malloc(80);
    snprintf(paths[i], 80, "app/layer/pkg_%02zu/module_%05zu.js", i % 50, i);
    path_lens[i] = strlen(paths[i]);
    datas[i] = payload;
    data_lens[i] = 64 + ((i * 41) % 448);
    modes[i] = 0644;
  }

  /* Verify all 3 writers produce archives with byte-exact identical metadata digest */
  uint64_t meta[8] = {'0', 0644, 0, 0, 1700000000, 0, 0, 0};
  uint64_t clv_len = 0;
  for (size_t i = 0; i < N; i++) {
    meta[CLEVER_TAR_W_MODE] = modes[i];
    clv_len = clever_tar_write_entry(out_clv, out_cap, clv_len,
                                     (const uint8_t *)paths[i], path_lens[i],
                                     NULL, 0, datas[i], data_lens[i], meta, 8, CLEVER_TAR_F_STRICT);
  }
  clv_len = clever_tar_write_finish(out_clv, out_cap, clv_len);

  size_t la_len = write_libarchive_batch((const char *const *)paths, datas, data_lens, modes, N, out_la, out_cap);
  int64_t rs_len = rust_tar_write_batch((const char *const *)paths, path_lens, datas, data_lens, modes, N, out_rs, out_cap);

  bench_stats s1, s2, s3;
  if (run_clever_scan(out_clv, (size_t)clv_len, scratch, sizeof(scratch), &s1) != 0) exit(1);
  if (run_clever_scan(out_la, la_len, scratch, sizeof(scratch), &s2) != 0) exit(1);
  if (run_clever_scan(out_rs, (size_t)rs_len, scratch, sizeof(scratch), &s3) != 0) exit(1);
  assert_stats_eq("write-5k", "libarchive_written", &s1, &s2);
  assert_stats_eq("write-5k", "rust_written", &s1, &s3);

  double t_clv[64], t_la[64], t_rs[64];
  const int iters = 5;
  for (int r = 0; r < rounds; r++) {
    double t0;
    if ((r & 1) == 0) {
      t0 = now_ns();
      for (int it = 0; it < iters; it++) {
        uint64_t off = 0;
        for (size_t i = 0; i < N; i++) {
          meta[CLEVER_TAR_W_MODE] = modes[i];
          off = clever_tar_write_entry(out_clv, out_cap, off, (const uint8_t *)paths[i], path_lens[i],
                                       NULL, 0, datas[i], data_lens[i], meta, 8, CLEVER_TAR_F_STRICT);
        }
        off = clever_tar_write_finish(out_clv, out_cap, off);
      }
      t_clv[r] = (now_ns() - t0) / (double)iters;

      t0 = now_ns();
      for (int it = 0; it < iters; it++) write_libarchive_batch((const char *const *)paths, datas, data_lens, modes, N, out_la, out_cap);
      t_la[r] = (now_ns() - t0) / (double)iters;

      t0 = now_ns();
      for (int it = 0; it < iters; it++) rust_tar_write_batch((const char *const *)paths, path_lens, datas, data_lens, modes, N, out_rs, out_cap);
      t_rs[r] = (now_ns() - t0) / (double)iters;
    } else {
      t0 = now_ns();
      for (int it = 0; it < iters; it++) rust_tar_write_batch((const char *const *)paths, path_lens, datas, data_lens, modes, N, out_rs, out_cap);
      t_rs[r] = (now_ns() - t0) / (double)iters;

      t0 = now_ns();
      for (int it = 0; it < iters; it++) write_libarchive_batch((const char *const *)paths, datas, data_lens, modes, N, out_la, out_cap);
      t_la[r] = (now_ns() - t0) / (double)iters;

      t0 = now_ns();
      for (int it = 0; it < iters; it++) {
        uint64_t off = 0;
        for (size_t i = 0; i < N; i++) {
          meta[CLEVER_TAR_W_MODE] = modes[i];
          off = clever_tar_write_entry(out_clv, out_cap, off, (const uint8_t *)paths[i], path_lens[i],
                                       NULL, 0, datas[i], data_lens[i], meta, 8, CLEVER_TAR_F_STRICT);
        }
        off = clever_tar_write_finish(out_clv, out_cap, off);
      }
      t_clv[r] = (now_ns() - t0) / (double)iters;
    }
  }

  double mc = median(t_clv, rounds) / 1e3;
  double ml = median(t_la, rounds) / 1e3;
  double mr = median(t_rs, rounds) / 1e3;
  double mb = (double)clv_len / (1024.0 * 1024.0);
  printf("%-18s | %6.1f MB | %5zu ent | %8.1f us |       —     | %9.1f us | %8.1f us | %6.2fx / %5.2fx |        —        | dig=%016" PRIx64 "\n",
         "write-5k-files", mb, N, mc, ml, mr, ml / mc, mr / mc, s1.digest);

  for (size_t i = 0; i < N; i++) free(paths[i]);
  free(paths); free(path_lens); free(datas); free(data_lens); free(modes);
  free(out_clv); free(out_la); free(out_rs);
}

int main(int argc, char **argv) {
  int rounds = (argc > 1) ? atoi(argv[1]) : 11;
  if (rounds < 3) rounds = 3;
  if (rounds > 64) rounds = 64;

  printf("Native Paired Benchmark (%d rounds, -O3 -mcpu=native vs libarchive %s vs Rust tar 0.4.46)\n",
         rounds, archive_version_number() ? archive_version_details() : "3.8.11");
  printf("%-18s | %9s | %9s | %11s | %11s | %12s | %11s | %15s | %15s | %s\n",
         "Workload", "Size", "Entries", "Clever scan", "Clever strm", "libarchive", "Rust tar",
         "scan vs LA/Rust", "strm vs LA/Rust", "Verified Digest");
  printf("-------------------+-----------+-----------+-------------+-------------+--------------+-------------+-----------------+-----------------+---------------------\n");

  size_t len1 = 0, len2 = 0, len3 = 0;
  uint8_t *c1 = build_10k_small(&len1);
  uint8_t *c2 = build_mixed_repo(&len2);
  uint8_t *c3 = build_large_blobs(&len3);

  bench_read_workload("10k-small-files", c1, len1, 10, rounds);
  bench_read_workload("mixed-repo-tree", c2, len2, 10, rounds);
  bench_read_workload("large-blobs-64m", c3, len3, 50, rounds);
  bench_write_workload(rounds);

  free(c1); free(c2); free(c3);
  return 0;
}
