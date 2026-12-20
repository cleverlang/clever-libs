/*
 * tests/c/test_tar.c — Comprehensive unit, spec, interop, and anti-smuggling test suite
 * for clever-tar (verified against libarchive 3.8.11 & Rust tar 0.4.46).
 */
#include <archive.h>
#include <archive_entry.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "clever_tar.h"
#include "rust_tar.h"

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond, fmt, ...)                                                  \
  do {                                                                         \
    if (cond) {                                                                \
      g_pass++;                                                                \
    } else {                                                                   \
      g_fail++;                                                                \
      fprintf(stderr, "FAIL [%s:%d]: " fmt "\n", __FILE__, __LINE__,           \
              ##__VA_ARGS__);                                                  \
    }                                                                          \
  } while (0)

static void finalize_raw_header(uint8_t *hdr, int signed_mode) {
  memset(hdr + 148, ' ', 8);
  int64_t sum = 0;
  for (int i = 0; i < 512; i++) {
    sum += signed_mode ? (int8_t)hdr[i] : (uint8_t)hdr[i];
  }
  if (sum < 0) sum = 0;
  snprintf((char *)(hdr + 148), 8, "%06lo", (unsigned long)sum);
  hdr[154] = '\0';
  hdr[155] = ' ';
}

static void make_raw_ustar_hdr(uint8_t *hdr, const char *name, const char *prefix,
                               char typeflag, uint64_t size, uint32_t mode,
                               const char *linkname) {
  memset(hdr, 0, 512);
  if (name) {
    size_t n = strlen(name);
    if (n > 100) n = 100;
    memcpy(hdr, name, n);
  }
  snprintf((char *)(hdr + 100), 8, "%07o", mode & 07777u);
  snprintf((char *)(hdr + 108), 8, "%07o", 1000u);
  snprintf((char *)(hdr + 116), 8, "%07o", 1000u);
  snprintf((char *)(hdr + 124), 12, "%011llo", (unsigned long long)size);
  snprintf((char *)(hdr + 136), 12, "%011llo", (unsigned long long)1700000000ULL);
  hdr[156] = (uint8_t)typeflag;
  if (linkname) {
    size_t ln = strlen(linkname);
    if (ln > 100) ln = 100;
    memcpy(hdr + 157, linkname, ln);
  }
  memcpy(hdr + 257, "ustar\0", 6);
  memcpy(hdr + 263, "00", 2);
  if (prefix) {
    size_t pn = strlen(prefix);
    if (pn > 155) pn = 155;
    memcpy(hdr + 345, prefix, pn);
  }
  finalize_raw_header(hdr, 0);
}

static uint64_t fnv_u64(uint64_t h, uint64_t v) {
  return (h ^ v) * 1099511628211ULL;
}
static uint64_t fnv_bytes(uint64_t h, const uint8_t *p, size_t n) {
  for (size_t i = 0; i < n; i++) h = (h ^ (uint64_t)p[i]) * 1099511628211ULL;
  return h;
}

static int libarchive_scan(const uint8_t *buf, size_t len, uint64_t *out_entries,
                           uint64_t *out_data, uint64_t *out_digest) {
  struct archive *a = archive_read_new();
  archive_read_support_format_tar(a);
  if (archive_read_open_memory(a, buf, len) != ARCHIVE_OK) {
    archive_read_free(a);
    return -1;
  }
  struct archive_entry *ae = NULL;
  uint64_t entries = 0, data = 0, digest = 14695981039346656037ULL;
  int r;
  while ((r = archive_read_next_header(a, &ae)) == ARCHIVE_OK) {
    const char *path = archive_entry_pathname(ae);
    const char *link = archive_entry_symlink(ae);
    if (!link) link = archive_entry_hardlink(ae);
    mode_t ft = archive_entry_filetype(ae);
    uint64_t tf = '0';
    if (archive_entry_hardlink(ae)) tf = '1';
    else if (ft == AE_IFLNK) tf = '2';
    else if (ft == AE_IFCHR) tf = '3';
    else if (ft == AE_IFBLK) tf = '4';
    else if (ft == AE_IFDIR) tf = '5';
    else if (ft == AE_IFIFO) tf = '6';
    uint64_t mode = (uint64_t)(archive_entry_perm(ae) & 07777);
    uint64_t sz = (uint64_t)archive_entry_size(ae);
    size_t plen = path ? strlen(path) : 0;
    size_t llen = link ? strlen(link) : 0;
    entries++;
    data += sz;
    digest = fnv_u64(digest, tf);
    digest = fnv_u64(digest, mode);
    digest = fnv_u64(digest, sz);
    digest = fnv_u64(digest, plen);
    if (plen) digest = fnv_bytes(digest, (const uint8_t *)path, plen);
    digest = fnv_u64(digest, llen);
    if (llen) digest = fnv_bytes(digest, (const uint8_t *)link, llen);
    archive_read_data_skip(a);
  }
  archive_read_free(a);
  if (r != ARCHIVE_EOF) return -2;
  *out_entries = entries;
  *out_data = data;
  *out_digest = digest;
  return 0;
}

static void test_writer_and_interop(void) {
  uint8_t *buf = calloc(1, 256 * 1024);
  uint8_t scratch[4096];
  uint64_t off = 0;
  uint64_t meta[8] = {0};

  /* 1. Regular file (plain USTAR) */
  const char *p1 = "etc/config.json";
  const char *d1 = "{\"ok\":true}\n";
  meta[CLEVER_TAR_W_TYPEFLAG] = '0';
  meta[CLEVER_TAR_W_MODE] = 0644;
  meta[CLEVER_TAR_W_UID] = 1000;
  meta[CLEVER_TAR_W_GID] = 1000;
  meta[CLEVER_TAR_W_MTIME] = 1700000001;
  off = clever_tar_write_entry(buf, 256 * 1024, off,
                               (const uint8_t *)p1, strlen(p1),
                               NULL, 0,
                               (const uint8_t *)d1, strlen(d1),
                               meta, 8, CLEVER_TAR_F_STRICT);
  CHECK(clever_tar_ok(off) && off == 1024, "write plain USTAR off=%" PRIu64, off);

  /* 2. Directory */
  const char *p2 = "app/bin/";
  meta[CLEVER_TAR_W_TYPEFLAG] = '5';
  meta[CLEVER_TAR_W_MODE] = 0755;
  off = clever_tar_write_entry(buf, 256 * 1024, off,
                               (const uint8_t *)p2, strlen(p2),
                               NULL, 0, NULL, 0, meta, 8, CLEVER_TAR_F_STRICT);
  CHECK(clever_tar_ok(off) && off == 1536, "write dir off=%" PRIu64, off);

  /* 3. Confined relative symlink inside app/bin/ */
  const char *p3 = "app/bin/current";
  const char *l3 = "../lib/v1.so";
  meta[CLEVER_TAR_W_TYPEFLAG] = '2';
  meta[CLEVER_TAR_W_MODE] = 0777;
  off = clever_tar_write_entry(buf, 256 * 1024, off,
                               (const uint8_t *)p3, strlen(p3),
                               (const uint8_t *)l3, strlen(l3),
                               NULL, 0, meta, 8, CLEVER_TAR_F_STRICT);
  CHECK(clever_tar_ok(off), "write confined symlink");

  /* 4. Hardlink */
  const char *p4 = "app/config-link.json";
  const char *l4 = "etc/config.json";
  meta[CLEVER_TAR_W_TYPEFLAG] = '1';
  meta[CLEVER_TAR_W_MODE] = 0644;
  off = clever_tar_write_entry(buf, 256 * 1024, off,
                               (const uint8_t *)p4, strlen(p4),
                               (const uint8_t *)l4, strlen(l4),
                               NULL, 0, meta, 8, CLEVER_TAR_F_STRICT);
  CHECK(clever_tar_ok(off), "write hardlink");

  /* 5. USTAR prefix+name split (> 100 bytes, splittable at '/') */
  char long_ustar[180];
  memset(long_ustar, 0, sizeof(long_ustar));
  snprintf(long_ustar, sizeof(long_ustar),
           "usr/local/share/containers/layers/sha256_0123456789abcdef0123456789abcdef/"
           "sub/deep/directory/component/file_name_ustar_split.txt");
  const char *d5 = "ustar-split-payload";
  meta[CLEVER_TAR_W_TYPEFLAG] = '0';
  meta[CLEVER_TAR_W_MODE] = 0640;
  off = clever_tar_write_entry(buf, 256 * 1024, off,
                               (const uint8_t *)long_ustar, strlen(long_ustar),
                               NULL, 0,
                               (const uint8_t *)d5, strlen(d5),
                               meta, 8, CLEVER_TAR_F_STRICT);
  CHECK(clever_tar_ok(off), "write USTAR prefix-split entry");

  /* 6. Auto PAX 'x' entry (> 256 bytes path + large UID) */
  char very_long[320];
  memset(very_long, 'a', 300);
  memcpy(very_long, "pax/", 4);
  very_long[300] = '\0';
  const char *d6 = "pax-extended-payload";
  meta[CLEVER_TAR_W_TYPEFLAG] = '0';
  meta[CLEVER_TAR_W_MODE] = 0600;
  meta[CLEVER_TAR_W_UID] = 5000000ULL; /* > 2^21 -> forces PAX uid */
  off = clever_tar_write_entry(buf, 256 * 1024, off,
                               (const uint8_t *)very_long, strlen(very_long),
                               NULL, 0,
                               (const uint8_t *)d6, strlen(d6),
                               meta, 8, CLEVER_TAR_F_STRICT);
  CHECK(clever_tar_ok(off), "write auto-PAX entry");

  /* Finish archive */
  off = clever_tar_write_finish(buf, 256 * 1024, off);
  CHECK(clever_tar_ok(off) && (off % 512 == 0), "write finish off=%" PRIu64, off);

  /* Scan with clever-tar */
  uint64_t stats[8] = {0};
  uint64_t cnt = clever_tar_scan_all(buf, off, CLEVER_TAR_F_STRICT, stats, 8, scratch, sizeof(scratch));
  CHECK(clever_tar_ok(cnt) && cnt == 6, "clever scan count=%" PRIu64, cnt);
  CHECK(stats[CLEVER_TAR_S_FILES] == 3, "files=%" PRIu64, stats[CLEVER_TAR_S_FILES]);
  CHECK(stats[CLEVER_TAR_S_DIRS] == 1, "dirs=%" PRIu64, stats[CLEVER_TAR_S_DIRS]);
  CHECK(stats[CLEVER_TAR_S_LINKS] == 2, "links=%" PRIu64, stats[CLEVER_TAR_S_LINKS]);

  /* Cross-verify byte-exact digest against libarchive 3.8.11 AND Rust tar 0.4.46! */
  uint64_t la_ent = 0, la_data = 0, la_dig = 0;
  int la_rc = libarchive_scan(buf, off, &la_ent, &la_data, &la_dig);
  CHECK(la_rc == 0 && la_ent == 6 && la_data == stats[CLEVER_TAR_S_DATA_BYTES] && la_dig == stats[CLEVER_TAR_S_DIGEST],
        "libarchive interop rc=%d ent=%" PRIu64 " dig=%016" PRIx64 " vs %016" PRIx64,
        la_rc, la_ent, la_dig, stats[CLEVER_TAR_S_DIGEST]);

  rust_tar_stats rs;
  int rs_rc = rust_tar_scan(buf, off, &rs);
  CHECK(rs_rc == 0 && rs.entries == 6 && rs.data_bytes == stats[CLEVER_TAR_S_DATA_BYTES] && rs.digest == stats[CLEVER_TAR_S_DIGEST],
        "rust tar interop rc=%d ent=%" PRIu64 " dig=%016" PRIx64 " vs %016" PRIx64,
        rs_rc, rs.entries, rs.digest, stats[CLEVER_TAR_S_DIGEST]);

  /* Streaming reader check of entry 6 UID via PAX */
  uint64_t st[24], en[16];
  CHECK(clever_tar_reader_init(st, 24, CLEVER_TAR_F_STRICT) == 0, "reader_init");
  int idx = 0;
  uint64_t r;
  while ((r = clever_tar_next(st, 24, buf, off, en, 16, scratch, sizeof(scratch))) == 1) {
    idx++;
    if (idx == 6) {
      CHECK(en[CLEVER_TAR_E_FORMAT] == CLEVER_TAR_FMT_PAX, "entry 6 format PAX");
      CHECK(en[CLEVER_TAR_E_UID] == 5000000ULL, "entry 6 PAX uid=%" PRIu64, en[CLEVER_TAR_E_UID]);
      CHECK(en[CLEVER_TAR_E_PATH_LEN] == 300, "entry 6 PAX path len=%" PRIu64, en[CLEVER_TAR_E_PATH_LEN]);
    }
  }
  CHECK(r == 0 && idx == 6, "streaming EOF r=%" PRIu64 " idx=%d", r, idx);
  free(buf);
}

static void test_pax_global_and_gnu_and_base256(void) {
  uint8_t scratch[4096];

  /* 1. PAX 'g' global header + 2 entries (one inheriting uid/mtime, one overriding with 'x') */
  uint8_t buf[8192];
  memset(buf, 0, sizeof(buf));
  const char *g_rec = "15 uid=9999999\n20 mtime=1712345678\n";
  make_raw_ustar_hdr(buf, "pax_global_header", NULL, 'g', strlen(g_rec), 0644, NULL);
  memcpy(buf + 512, g_rec, strlen(g_rec));
  make_raw_ustar_hdr(buf + 1024, "dir/one.txt", NULL, '0', 3, 0644, NULL);
  memcpy(buf + 1536, "abc", 3);
  const char *x_rec = "12 uid=4242\n27 mtime=1799999999.123456\n";
  make_raw_ustar_hdr(buf + 2048, "PaxHeader", NULL, 'x', strlen(x_rec), 0644, NULL);
  memcpy(buf + 2560, x_rec, strlen(x_rec));
  make_raw_ustar_hdr(buf + 3072, "dir/two.txt", NULL, '0', 2, 0644, NULL);
  memcpy(buf + 3584, "xy", 2);
  size_t total = 4096 + 1024; /* + 2 zero blocks */

  uint64_t st[24], en[16];
  clever_tar_reader_init(st, 24, CLEVER_TAR_F_STRICT);
  CHECK(clever_tar_next(st, 24, buf, total, en, 16, scratch, sizeof(scratch)) == 1, "pax g entry 1");
  CHECK(en[CLEVER_TAR_E_UID] == 9999999ULL && en[CLEVER_TAR_E_MTIME] == 1712345678ULL,
        "pax g inherited uid=%" PRIu64 " mtime=%" PRIu64, en[CLEVER_TAR_E_UID], en[CLEVER_TAR_E_MTIME]);
  CHECK(clever_tar_next(st, 24, buf, total, en, 16, scratch, sizeof(scratch)) == 1, "pax g+x entry 2");
  CHECK(en[CLEVER_TAR_E_UID] == 4242ULL && en[CLEVER_TAR_E_MTIME] == 1799999999ULL,
        "pax x override uid=%" PRIu64 " mtime=%" PRIu64, en[CLEVER_TAR_E_UID], en[CLEVER_TAR_E_MTIME]);
  CHECK(clever_tar_next(st, 24, buf, total, en, 16, scratch, sizeof(scratch)) == 0, "pax g EOF");

  /* 2. GNU 'L' longname + 'K' longlink + GNU base-256 numeric fields */
  memset(buf, 0, sizeof(buf));
  const char *gnu_name = "gnu/very/long/symlink/path/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
  const char *gnu_link = "../../../../gnu/target/bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
  make_raw_ustar_hdr(buf, "././@LongLink", NULL, 'L', strlen(gnu_name) + 1, 0644, NULL);
  memcpy(buf + 257, "ustar  \0", 8);
  finalize_raw_header(buf, 0);
  memcpy(buf + 512, gnu_name, strlen(gnu_name) + 1);

  make_raw_ustar_hdr(buf + 1024, "././@LongLink", NULL, 'K', strlen(gnu_link) + 1, 0644, NULL);
  memcpy(buf + 1024 + 257, "ustar  \0", 8);
  finalize_raw_header(buf + 1024, 0);
  memcpy(buf + 1536, gnu_link, strlen(gnu_link) + 1);

  make_raw_ustar_hdr(buf + 2048, "short", NULL, '2', 0, 0777, "shortlink");
  memcpy(buf + 2048 + 257, "ustar  \0", 8);
  /* Base-256 positive UID = 0x01020304 (16909060) */
  uint8_t b256_uid[8] = {0x80, 0x00, 0x00, 0x00, 0x01, 0x02, 0x03, 0x04};
  memcpy(buf + 2048 + 108, b256_uid, 8);
  /* Base-256 negative mtime = -100 */
  uint8_t b256_mtime[12] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x9C};
  memcpy(buf + 2048 + 136, b256_mtime, 12);
  finalize_raw_header(buf + 2048, 0);

  clever_tar_reader_init(st, 24, CLEVER_TAR_F_STRICT);
  uint64_t gr = clever_tar_next(st, 24, buf, 2560 + 1024, en, 16, scratch, sizeof(scratch));
  CHECK(gr == 1, "GNU L+K+base256 accepted (r=%" PRIu64 " err=%" PRIu64 ")", gr, clever_tar_error_code(gr));
  CHECK(en[CLEVER_TAR_E_UID] == 0x01020304ULL, "base-256 positive UID=%" PRIu64, en[CLEVER_TAR_E_UID]);
  CHECK((int64_t)en[CLEVER_TAR_E_MTIME] == -100, "base-256 negative mtime=%" PRId64, (int64_t)en[CLEVER_TAR_E_MTIME]);
  CHECK(en[CLEVER_TAR_E_PATH_LEN] == strlen(gnu_name), "GNU L path len");
  CHECK(en[CLEVER_TAR_E_LINK_LEN] == strlen(gnu_link), "GNU K link len");

  /* 3. Signed checksum legacy V7 test (byte >= 0x80 in name) */
  memset(buf, 0, sizeof(buf));
  make_raw_ustar_hdr(buf, "caf\xc3\xa9.txt", NULL, '0', 0, 0644, NULL);
  finalize_raw_header(buf, 1); /* signed checksum! */
  uint64_t stats[8];
  uint64_t r_strict = clever_tar_scan_all(buf, 1536, CLEVER_TAR_F_STRICT, stats, 8, scratch, sizeof(scratch));
  CHECK(clever_tar_is_error(r_strict) && clever_tar_error_code(r_strict) == CLEVER_TAR_ERR_BAD_CHECKSUM,
        "signed checksum rejected in strict mode");
  uint64_t r_signed = clever_tar_scan_all(buf, 1536, CLEVER_TAR_F_ALLOW_SIGNED_CHKSUM, stats, 8, scratch, sizeof(scratch));
  CHECK(clever_tar_ok(r_signed) && r_signed == 1, "signed checksum accepted with F_ALLOW_SIGNED_CHKSUM");
}

static void test_security_rejections(void) {
  uint8_t scratch[4096];
  uint64_t stats[8];
  uint8_t buf[4096];

  /* Path confinement standalone checks */
  const char *bad_abs[] = {"/etc/passwd", "/", "/a/b", "C:windows\\cmd.exe", "D:foo"};
  for (size_t i = 0; i < sizeof(bad_abs)/sizeof(bad_abs[0]); i++) {
    uint64_t r = clever_tar_validate_path((const uint8_t *)bad_abs[i], strlen(bad_abs[i]), CLEVER_TAR_F_STRICT);
    CHECK(clever_tar_is_error(r) && clever_tar_error_code(r) == CLEVER_TAR_ERR_PATH_ABSOLUTE,
          "reject abs '%s' (err=%" PRIu64 ")", bad_abs[i], clever_tar_error_code(r));
  }

  const char *bad_trav[] = {"..", "../etc/passwd", "a/../b", "a/b/..", "./../x", "a/b\\c", "foo\\..\\bar"};
  for (size_t i = 0; i < sizeof(bad_trav)/sizeof(bad_trav[0]); i++) {
    uint64_t r = clever_tar_validate_path((const uint8_t *)bad_trav[i], strlen(bad_trav[i]), CLEVER_TAR_F_STRICT);
    CHECK(clever_tar_is_error(r) && clever_tar_error_code(r) == CLEVER_TAR_ERR_PATH_TRAVERSAL,
          "reject trav '%s' (err=%" PRIu64 ")", bad_trav[i], clever_tar_error_code(r));
  }

  const uint8_t nul_path[] = {'a', '/', 'b', 0, 'c'};
  uint64_t rn = clever_tar_validate_path(nul_path, sizeof(nul_path), CLEVER_TAR_F_STRICT);
  CHECK(clever_tar_is_error(rn) && clever_tar_error_code(rn) == CLEVER_TAR_ERR_PATH_NUL, "reject embedded NUL");

  /* Safe paths with dots (must PASS!) */
  const char *good_paths[] = {"a/b.txt", ".gitignore", "dir/.hidden/..weird", "a/.../b", "./ok/file.tar.gz"};
  for (size_t i = 0; i < sizeof(good_paths)/sizeof(good_paths[0]); i++) {
    uint64_t r = clever_tar_validate_path((const uint8_t *)good_paths[i], strlen(good_paths[i]), CLEVER_TAR_F_STRICT);
    CHECK(r == 0, "accept safe path '%s' (err=%" PRIu64 ")", good_paths[i], clever_tar_error_code(r));
  }

  /* Symlink escape checks */
  CHECK(clever_tar_error_code(clever_tar_validate_symlink((const uint8_t *)"link", 4, (const uint8_t *)"../etc/passwd", 13, 0)) == CLEVER_TAR_ERR_SYMLINK_ESCAPE, "symlink root .. escape");
  CHECK(clever_tar_error_code(clever_tar_validate_symlink((const uint8_t *)"a/link", 6, (const uint8_t *)"../../etc/passwd", 16, 0)) == CLEVER_TAR_ERR_SYMLINK_ESCAPE, "symlink depth-1 ../../ escape");
  CHECK(clever_tar_error_code(clever_tar_validate_symlink((const uint8_t *)"a/b/link", 8, (const uint8_t *)"/etc/passwd", 11, 0)) == CLEVER_TAR_ERR_SYMLINK_ESCAPE, "symlink abs escape");
  CHECK(clever_tar_error_code(clever_tar_validate_symlink((const uint8_t *)"a/link", 6, (const uint8_t *)"../../a/ok", 10, 0)) == CLEVER_TAR_ERR_SYMLINK_ESCAPE, "symlink transient escape");
  CHECK(clever_tar_validate_symlink((const uint8_t *)"a/b/link", 8, (const uint8_t *)"../../c/file", 12, 0) == 0, "symlink confined ../../c/file from depth 2");

  /* Archive-level ZipSlip via USTAR prefix + name boundary smuggling */
  memset(buf, 0, sizeof(buf));
  make_raw_ustar_hdr(buf, "../etc/passwd", "safe", '0', 0, 0644, NULL);
  uint64_t r = clever_tar_scan_all(buf, 1536, CLEVER_TAR_F_STRICT, stats, 8, scratch, sizeof(scratch));
  CHECK(clever_tar_error_code(r) == CLEVER_TAR_ERR_PATH_TRAVERSAL, "reject USTAR prefix+name traversal");

  /* Hardlink escape */
  memset(buf, 0, sizeof(buf));
  make_raw_ustar_hdr(buf, "innocent", NULL, '1', 0, 0644, "/etc/shadow");
  r = clever_tar_scan_all(buf, 1536, CLEVER_TAR_F_STRICT, stats, 8, scratch, sizeof(scratch));
  CHECK(clever_tar_error_code(r) == CLEVER_TAR_ERR_HARDLINK_ESCAPE, "reject hardlink abs escape");

  /* PAX vs USTAR conflicting non-zero size smuggling */
  memset(buf, 0, sizeof(buf));
  const char *pax_sz = "12 size=512\n";
  make_raw_ustar_hdr(buf, "PaxHeader", NULL, 'x', strlen(pax_sz), 0644, NULL);
  memcpy(buf + 512, pax_sz, strlen(pax_sz));
  make_raw_ustar_hdr(buf + 1024, "smuggle.bin", NULL, '0', 100, 0644, NULL); /* USTAR=100 vs PAX=512! */
  r = clever_tar_scan_all(buf, 3072, CLEVER_TAR_F_STRICT, stats, 8, scratch, sizeof(scratch));
  CHECK(clever_tar_error_code(r) == CLEVER_TAR_ERR_PAX_CONFLICT, "reject PAX vs USTAR size conflict (err=%" PRIu64 ")", clever_tar_error_code(r));

  /* Duplicate PAX path smuggling */
  memset(buf, 0, sizeof(buf));
  const char *pax_dup = "14 path=safe1\n14 path=safe2\n";
  make_raw_ustar_hdr(buf, "PaxHeader", NULL, 'x', strlen(pax_dup), 0644, NULL);
  memcpy(buf + 512, pax_dup, strlen(pax_dup));
  make_raw_ustar_hdr(buf + 1024, "fallback", NULL, '0', 0, 0644, NULL);
  r = clever_tar_scan_all(buf, 2560, CLEVER_TAR_F_STRICT, stats, 8, scratch, sizeof(scratch));
  CHECK(clever_tar_error_code(r) == CLEVER_TAR_ERR_PAX_CONFLICT, "reject duplicate PAX path");

  /* PAX 'x' + GNU 'L' simultaneous smuggling */
  memset(buf, 0, sizeof(buf));
  const char *pax_p = "14 path=fromx\n";
  make_raw_ustar_hdr(buf, "PaxHeader", NULL, 'x', strlen(pax_p), 0644, NULL);
  memcpy(buf + 512, pax_p, strlen(pax_p));
  make_raw_ustar_hdr(buf + 1024, "././@LongLink", NULL, 'L', 6, 0644, NULL);
  memcpy(buf + 1536, "fromL\0", 6);
  make_raw_ustar_hdr(buf + 2048, "fallback", NULL, '0', 0, 0644, NULL);
  r = clever_tar_scan_all(buf, 3584, CLEVER_TAR_F_STRICT, stats, 8, scratch, sizeof(scratch));
  CHECK(clever_tar_error_code(r) == CLEVER_TAR_ERR_PAX_CONFLICT, "reject PAX x + GNU L mix");

  /* Dangling PAX 'x' before EOF */
  memset(buf, 0, sizeof(buf));
  make_raw_ustar_hdr(buf, "PaxHeader", NULL, 'x', strlen(pax_p), 0644, NULL);
  memcpy(buf + 512, pax_p, strlen(pax_p));
  r = clever_tar_scan_all(buf, 2048, CLEVER_TAR_F_STRICT, stats, 8, scratch, sizeof(scratch));
  CHECK(clever_tar_error_code(r) == CLEVER_TAR_ERR_DANGLING_META, "reject dangling PAX x");

  /* Non-zero size on directory / symlink */
  memset(buf, 0, sizeof(buf));
  make_raw_ustar_hdr(buf, "dir/", NULL, '5', 16, 0755, NULL);
  r = clever_tar_scan_all(buf, 2048, CLEVER_TAR_F_STRICT, stats, 8, scratch, sizeof(scratch));
  CHECK(clever_tar_error_code(r) == CLEVER_TAR_ERR_NONZERO_SPECIAL, "reject non-zero size dir");

  /* Checksum forgery: 1-bit flip */
  memset(buf, 0, sizeof(buf));
  make_raw_ustar_hdr(buf, "ok.txt", NULL, '0', 0, 0644, NULL);
  buf[0] ^= 0x01;
  r = clever_tar_scan_all(buf, 1536, CLEVER_TAR_F_STRICT, stats, 8, scratch, sizeof(scratch));
  CHECK(clever_tar_error_code(r) == CLEVER_TAR_ERR_BAD_CHECKSUM, "reject 1-bit header tamper");

  /* Checksum forgery: base-256 in checksum field */
  memset(buf, 0, sizeof(buf));
  make_raw_ustar_hdr(buf, "ok.txt", NULL, '0', 0, 0644, NULL);
  uint64_t csum = clever_tar_header_checksum(buf, 512, 0) & 0xFFFFFFFFULL;
  buf[148] = 0x80; buf[149] = 0; buf[150] = 0; buf[151] = 0;
  buf[152] = (csum >> 24) & 0xFF; buf[153] = (csum >> 16) & 0xFF;
  buf[154] = (csum >> 8) & 0xFF;  buf[155] = csum & 0xFF;
  r = clever_tar_scan_all(buf, 1536, CLEVER_TAR_F_STRICT, stats, 8, scratch, sizeof(scratch));
  CHECK(clever_tar_error_code(r) == CLEVER_TAR_ERR_BAD_CHECKSUM, "reject base-256 checksum forgery");

  /* Malformed PAX framing: leading zero, bad length, missing LF, NUL in path */
  const char *bad_pax[] = {"010 path=a\n", "99 path=a\n", "11 path=a!", "8 =val\n", "5 a\n"};
  for (size_t i = 0; i < sizeof(bad_pax)/sizeof(bad_pax[0]); i++) {
    uint64_t out[5];
    uint64_t pr = clever_tar_parse_pax_record((const uint8_t *)bad_pax[i], strlen(bad_pax[i]), 0, strlen(bad_pax[i]), out, 5);
    CHECK(clever_tar_is_error(pr), "reject bad PAX '%s'", bad_pax[i]);
  }
}

int main(void) {
  test_writer_and_interop();
  test_pax_global_and_gnu_and_base256();
  test_security_rejections();
  printf("test_tar: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
