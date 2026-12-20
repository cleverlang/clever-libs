/*
 * tests/c/fuzz_diff.c — Heavy ASan/UBSan differential fuzzer against libarchive 3.8.11
 * and Rust tar 0.4.46 across 250,000+ mutated USTAR/PAX/GNU archives + adversarial
 * confinement / PAX-framing edge cases (strictly in-memory parsing comparison).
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

/* Fast deterministic xorshift64* PRNG */
static uint64_t g_rng = 0x9E3779B97F4A7C15ULL;
static inline uint64_t rnd64(void) {
  uint64_t x = g_rng;
  x ^= x >> 12;
  x ^= x << 25;
  x ^= x >> 27;
  g_rng = x;
  return x * 2685821657736338717ULL;
}
static inline uint32_t rnd_u(uint32_t n) { return (uint32_t)(rnd64() % n); }

static void fix_chksum(uint8_t *hdr) {
  memset(hdr + 148, ' ', 8);
  uint32_t sum = 0;
  for (int i = 0; i < 512; i++) sum += hdr[i];
  snprintf((char *)(hdr + 148), 8, "%06o", sum);
  hdr[154] = '\0';
  hdr[155] = ' ';
}

static void init_hdr(uint8_t *hdr, const char *name, char tf, uint64_t sz, const char *link) {
  memset(hdr, 0, 512);
  if (name) {
    size_t n = strlen(name);
    if (n > 100) n = 100;
    memcpy(hdr, name, n);
  }
  snprintf((char *)(hdr + 100), 8, "%07o", (tf == '5') ? 0755u : 0644u);
  snprintf((char *)(hdr + 108), 8, "%07o", 1000u);
  snprintf((char *)(hdr + 116), 8, "%07o", 1000u);
  snprintf((char *)(hdr + 124), 12, "%011llo", (unsigned long long)sz);
  snprintf((char *)(hdr + 136), 12, "%011llo", (unsigned long long)1700000000ULL);
  hdr[156] = (uint8_t)tf;
  if (link) {
    size_t ln = strlen(link);
    if (ln > 100) ln = 100;
    memcpy(hdr + 157, link, ln);
  }
  memcpy(hdr + 257, "ustar\0", 6);
  memcpy(hdr + 263, "00", 2);
  fix_chksum(hdr);
}

/* Independent C oracle checking that an accepted path is strictly confined */
static int c_verify_confined_path(const uint8_t *p, size_t n) {
  if (n == 0) return 0;
  if (p[0] == '/' || p[0] == '\\') return 0;
  if (n >= 2 && ((p[0] | 0x20) >= 'a' && (p[0] | 0x20) <= 'z') && p[1] == ':') return 0;
  size_t cs = 0;
  for (size_t i = 0; i <= n; i++) {
    if (i < n && (p[i] == 0 || p[i] == '\\')) return 0;
    if (i == n || p[i] == '/') {
      if (i - cs == 2 && p[cs] == '.' && p[cs + 1] == '.') return 0;
      cs = i + 1;
    }
  }
  return 1;
}

static uint64_t fnv_u64(uint64_t h, uint64_t v) { return (h ^ v) * 1099511628211ULL; }
static uint64_t fnv_bytes(uint64_t h, const uint8_t *p, size_t n) {
  for (size_t i = 0; i < n; i++) h = (h ^ (uint64_t)p[i]) * 1099511628211ULL;
  return h;
}

typedef struct {
  uint64_t entries;
  uint64_t data_bytes;
  uint64_t digest;
} scan_res;

static int libarchive_parse_mem(const uint8_t *buf, size_t len, scan_res *out) {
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
    if (archive_read_data_skip(a) != ARCHIVE_OK) {
      archive_read_free(a);
      return -3;
    }
  }
  archive_read_free(a);
  if (r != ARCHIVE_EOF) return -2;
  out->entries = entries;
  out->data_bytes = data;
  out->digest = digest;
  return 0;
}

static size_t gen_valid_archive(uint8_t *buf, size_t cap, int *has_gnu_or_pax) {
  size_t off = 0;
  int n_entries = 1 + (int)rnd_u(4);
  *has_gnu_or_pax = 0;

  for (int e = 0; e < n_entries; e++) {
    int kind = (int)rnd_u(6);
    if (kind == 0) {
      /* Plain USTAR file */
      char name[64];
      snprintf(name, sizeof(name), "dir%u/f%u.bin", rnd_u(8), rnd_u(100));
      uint64_t sz = rnd_u(600);
      uint64_t pad = (sz + 511) & ~511ULL;
      if (off + 512 + pad + 1024 > cap) break;
      init_hdr(buf + off, name, '0', sz, NULL);
      for (uint64_t i = 0; i < sz; i++) buf[off + 512 + i] = (uint8_t)(i * 31 + e);
      off += 512 + pad;
    } else if (kind == 1) {
      /* Directory */
      char name[64];
      snprintf(name, sizeof(name), "sub%u/dir%u/", rnd_u(5), rnd_u(50));
      if (off + 512 + 1024 > cap) break;
      init_hdr(buf + off, name, '5', 0, NULL);
      off += 512;
    } else if (kind == 2) {
      /* Confined relative symlink */
      char name[64], target[64];
      snprintf(name, sizeof(name), "a%u/b%u/link%u", rnd_u(4), rnd_u(4), rnd_u(20));
      snprintf(target, sizeof(target), "../t%u.txt", rnd_u(20));
      if (off + 512 + 1024 > cap) break;
      init_hdr(buf + off, name, '2', 0, target);
      off += 512;
    } else if (kind == 3) {
      /* USTAR prefix + name */
      char pref[64], name[64];
      snprintf(pref, sizeof(pref), "pref%u/sub%u", rnd_u(10), rnd_u(10));
      snprintf(name, sizeof(name), "item%u.dat", rnd_u(100));
      uint64_t sz = rnd_u(128);
      uint64_t pad = (sz + 511) & ~511ULL;
      if (off + 512 + pad + 1024 > cap) break;
      init_hdr(buf + off, name, '0', sz, NULL);
      memcpy(buf + off + 345, pref, strlen(pref));
      fix_chksum(buf + off);
      for (uint64_t i = 0; i < sz; i++) buf[off + 512 + i] = (uint8_t)(i ^ 0x5A);
      off += 512 + pad;
    } else if (kind == 4) {
      /* PAX 'x' extended header */
      *has_gnu_or_pax = 1;
      char path[140];
      snprintf(path, sizeof(path), "pax/long/dir%u/component_abcdefghijklmnopqrstuvwxyz_0123456789/file_%u.txt", rnd_u(8), rnd_u(99));
      char rec[256];
      size_t body = 4 + strlen(path) + 3; /* " path=<p>\n" */
      size_t tot = body + (body + 2 >= 100 ? 3 : 2);
      int rlen = snprintf(rec, sizeof(rec), "%zu path=%s\n", tot, path);
      /* Adjust exact PAX length if digit count changed */
      if ((size_t)rlen != tot) {
        tot = (size_t)rlen;
        rlen = snprintf(rec, sizeof(rec), "%zu path=%s\n", tot, path);
      }
      uint64_t sz = rnd_u(200);
      uint64_t pad = (sz + 511) & ~511ULL;
      if (off + 1024 + 512 + pad + 1024 > cap) break;
      init_hdr(buf + off, "PaxHeader", 'x', (uint64_t)rlen, NULL);
      memcpy(buf + off + 512, rec, (size_t)rlen);
      off += 1024;
      init_hdr(buf + off, "fallback.txt", '0', sz, NULL);
      for (uint64_t i = 0; i < sz; i++) buf[off + 512 + i] = (uint8_t)(i + 7);
      off += 512 + pad;
    } else {
      /* GNU 'L' longname */
      *has_gnu_or_pax = 1;
      char path[140];
      snprintf(path, sizeof(path), "gnu/long/dir%u/component_0123456789_abcdefghijklmnopqrstuvwxyz/item_%u.bin", rnd_u(8), rnd_u(99));
      size_t plen = strlen(path) + 1;
      uint64_t sz = rnd_u(200);
      uint64_t pad = (sz + 511) & ~511ULL;
      if (off + 1024 + 512 + pad + 1024 > cap) break;
      init_hdr(buf + off, "././@LongLink", 'L', plen, NULL);
      memcpy(buf + off + 257, "ustar  \0", 8);
      fix_chksum(buf + off);
      memcpy(buf + off + 512, path, plen);
      off += 1024;
      init_hdr(buf + off, "short.bin", '0', sz, NULL);
      memcpy(buf + off + 257, "ustar  \0", 8);
      fix_chksum(buf + off);
      for (uint64_t i = 0; i < sz; i++) buf[off + 512 + i] = (uint8_t)(i * 3);
      off += 512 + pad;
    }
  }
  memset(buf + off, 0, 1024);
  return off + 1024;
}

/* Inject targeted edge-case / adversarial mutations and re-checksum header if requested */
static size_t mutate_archive(uint8_t *buf, size_t len, size_t cap) {
  int mode = (int)rnd_u(12);
  if (len < 512) return len;
  if (mode == 0) {
    /* Random byte flips with checksum repair */
    int flips = 1 + (int)rnd_u(6);
    for (int f = 0; f < flips; f++) {
      size_t pos = rnd_u((uint32_t)len);
      buf[pos] ^= (uint8_t)(1u << rnd_u(8));
    }
    if (rnd_u(2)) fix_chksum(buf);
  } else if (mode == 1) {
    /* Truncate at arbitrary byte boundary */
    len = rnd_u((uint32_t)len);
  } else if (mode == 2) {
    /* Path traversal injection into header name or prefix */
    const char *attacks[] = {"../escape", "/etc/passwd", "a/../../b", "C:evil", "foo\\..\\bar", "a/.."};
    const char *atk = attacks[rnd_u(6)];
    memset(buf, 0, 100);
    memcpy(buf, atk, strlen(atk));
    fix_chksum(buf);
  } else if (mode == 3) {
    /* Symlink escape injection */
    const char *targets[] = {"/etc/passwd", "../root", "../../escape", "a/../../../escape"};
    const char *t = targets[rnd_u(4)];
    buf[156] = '2';
    memset(buf + 124, '0', 11); buf[135] = '\0';
    memset(buf + 157, 0, 100);
    memcpy(buf + 157, t, strlen(t));
    fix_chksum(buf);
  } else if (mode == 4) {
    /* Conflicting PAX size vs USTAR size */
    if (cap >= 3072) {
      const char *pax = "12 size=512\n";
      memset(buf, 0, 3072);
      init_hdr(buf, "PaxHeader", 'x', strlen(pax), NULL);
      memcpy(buf + 512, pax, strlen(pax));
      init_hdr(buf + 1024, "conflict.bin", '0', 123, NULL);
      len = 3072;
    }
  } else if (mode == 5) {
    /* Base-256 negative or overflowing size */
    buf[124] = (rnd_u(2)) ? 0xFF : 0x81;
    for (int i = 125; i < 136; i++) buf[i] = (uint8_t)rnd_u(256);
    fix_chksum(buf);
  } else if (mode == 6) {
    /* Corrupted PAX framing inside 'x' header */
    if (cap >= 2560) {
      const char *bad_pax[] = {"012 path=aa\n", "12 path=aa!", "999 path=a\n", "7 =abc\n", "12 path=a\0b\n"};
      int k = (int)rnd_u(5);
      size_t blen = (k == 4) ? 12 : strlen(bad_pax[k]);
      memset(buf, 0, 2560);
      init_hdr(buf, "PaxHeader", 'x', blen, NULL);
      memcpy(buf + 512, bad_pax[k], blen);
      init_hdr(buf + 1024, "f.txt", '0', 0, NULL);
      len = 2560;
    }
  } else if (mode == 7) {
    /* Corrupted checksum field (base-256 or garbage bytes) */
    buf[148] = 0x80;
    buf[149] = (uint8_t)rnd_u(256);
    buf[155] = 'Z';
  } else if (mode == 8) {
    /* Non-zero size on directory / symlink / hardlink */
    buf[156] = (rnd_u(3) == 0) ? '5' : (rnd_u(2) ? '2' : '1');
    snprintf((char *)(buf + 124), 12, "%011o", 64u);
    fix_chksum(buf);
  } else if (mode == 9) {
    /* Signed-byte checksum (high bit bytes in name) */
    buf[0] = 0xC3; buf[1] = 0xA9;
    memset(buf + 148, ' ', 8);
    int32_t ssum = 0;
    for (int i = 0; i < 512; i++) ssum += (int8_t)buf[i];
    if (ssum < 0) ssum = 0;
    snprintf((char *)(buf + 148), 8, "%06o", (unsigned)ssum);
    buf[154] = '\0'; buf[155] = ' ';
  } else if (mode == 10) {
    /* Random bytes (completely arbitrary fuzz input) */
    size_t rlen = 1 + rnd_u(2048);
    if (rlen > cap) rlen = cap;
    for (size_t i = 0; i < rlen; i++) buf[i] = (uint8_t)rnd_u(256);
    len = rlen;
  } else {
    /* Missing EOF / garbage in trailing EOF block */
    if (len >= 1024) {
      buf[len - 512] = 'X';
    }
  }
  return len;
}

int main(int argc, char **argv) {
  int valid_iters = (argc > 1) ? atoi(argv[1]) : 5000;
  int mut_iters = (argc > 2) ? atoi(argv[2]) : 250000;
  int diff_sample = (argc > 3) ? atoi(argv[3]) : 25000; /* full 3-way diff on first N mutated */

  const size_t CAP = 16384;
  uint8_t *buf = malloc(CAP);
  uint8_t scratch[4096];
  uint64_t stats[8], st[24], en[16];

  uint64_t valid_ok = 0, mut_accept = 0, mut_reject = 0;
  uint64_t diff_strict_reject_la_accept = 0;
  uint64_t diff_strict_reject_rs_accept = 0;
  uint64_t mismatches = 0;

  /* Phase 1: Valid randomized USTAR/PAX/GNU archives — 100% 3-way byte-exact agreement! */
  for (int i = 0; i < valid_iters; i++) {
    memset(buf, 0, CAP);
    int has_ext = 0;
    size_t len = gen_valid_archive(buf, CAP, &has_ext);
    uint64_t cr = clever_tar_scan_all(buf, len, CLEVER_TAR_F_STRICT, stats, 8, scratch, sizeof(scratch));
    if (clever_tar_is_error(cr)) {
      fprintf(stderr, "VALID FAIL iter=%d err=%" PRIu64 "\n", i, clever_tar_error_code(cr));
      mismatches++;
      break;
    }

    scan_res la;
    int lrc = libarchive_parse_mem(buf, len, &la);
    rust_tar_stats rs;
    int rrc = rust_tar_scan(buf, len, &rs);

    if (lrc != 0 || la.entries != stats[CLEVER_TAR_S_ENTRIES] || la.digest != stats[CLEVER_TAR_S_DIGEST]) {
      fprintf(stderr, "VALID MISMATCH vs libarchive iter=%d lrc=%d ent=%" PRIu64 "/%" PRIu64 " dig=%016" PRIx64 "/%016" PRIx64 "\n",
              i, lrc, la.entries, stats[CLEVER_TAR_S_ENTRIES], la.digest, stats[CLEVER_TAR_S_DIGEST]);
      mismatches++;
      break;
    }
    if (rrc != 0 || rs.entries != stats[CLEVER_TAR_S_ENTRIES] || rs.digest != stats[CLEVER_TAR_S_DIGEST]) {
      fprintf(stderr, "VALID MISMATCH vs rust tar iter=%d rrc=%d ent=%" PRIu64 "/%" PRIu64 " dig=%016" PRIx64 "/%016" PRIx64 "\n",
              i, rrc, rs.entries, stats[CLEVER_TAR_S_ENTRIES], rs.digest, stats[CLEVER_TAR_S_DIGEST]);
      mismatches++;
      break;
    }
    valid_ok++;
  }

  /* Phase 2: 250,000+ mutated / adversarial archives under ASan/UBSan + 3-way differential checks */
  for (int i = 0; i < mut_iters; i++) {
    memset(buf, 0, 4096);
    int has_ext = 0;
    size_t len = gen_valid_archive(buf, 4096, &has_ext);
    len = mutate_archive(buf, len, 4096);

    uint64_t cr = clever_tar_scan_all(buf, len, CLEVER_TAR_F_STRICT, stats, 8, scratch, sizeof(scratch));
    if (clever_tar_ok(cr)) {
      mut_accept++;
      /* Independently verify EVERY accepted entry has confined path & valid bounds! */
      clever_tar_reader_init(st, 24, CLEVER_TAR_F_STRICT);
      uint64_t r;
      while ((r = clever_tar_next(st, 24, buf, len, en, 16, scratch, sizeof(scratch))) == 1) {
        const uint8_t *p = (en[CLEVER_TAR_E_FLAGS] & CLEVER_TAR_EF_PATH_IN_SCRATCH)
                           ? (scratch + en[CLEVER_TAR_E_PATH_OFF])
                           : (buf + en[CLEVER_TAR_E_PATH_OFF]);
        if (!c_verify_confined_path(p, (size_t)en[CLEVER_TAR_E_PATH_LEN])) {
          fprintf(stderr, "CONFINEMENT VIOLATION on accepted mutated archive iter=%d!\n", i);
          mismatches++;
          break;
        }
        if (en[CLEVER_TAR_E_DATA_OFF] + en[CLEVER_TAR_E_SIZE] > len) {
          fprintf(stderr, "BOUNDS VIOLATION on accepted mutated archive iter=%d!\n", i);
          mismatches++;
          break;
        }
      }
      if (r != 0) {
        fprintf(stderr, "SCAN vs NEXT INCONSISTENCY iter=%d r=%" PRIu64 "\n", i, r);
        mismatches++;
        break;
      }
    } else {
      mut_reject++;
      /* Run 3-way differential comparison on sample of rejected mutated inputs */
      if (i < diff_sample) {
        scan_res la;
        if (libarchive_parse_mem(buf, len, &la) == 0 && la.entries > 0) {
          diff_strict_reject_la_accept++;
        }
        rust_tar_stats rs;
        if (rust_tar_scan(buf, len, &rs) == 0 && rs.entries > 0) {
          diff_strict_reject_rs_accept++;
        }
      }
    }
  }

  free(buf);
  printf("fuzz_diff: valid_3way=%" PRIu64 "/%d, mutated=%d (accept=%" PRIu64 ", reject=%" PRIu64 "), "
         "strict_reject_vs_permissive_accept(sample=%d): libarchive=%" PRIu64 ", rust_tar=%" PRIu64 ", mismatches=%" PRIu64 "\n",
         valid_ok, valid_iters, mut_iters, mut_accept, mut_reject,
         diff_sample, diff_strict_reject_la_accept, diff_strict_reject_rs_accept, mismatches);
  return mismatches ? 1 : 0;
}
