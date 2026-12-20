/* Differential fuzzing of Clever's decoders against liblz4 (and lz4_flex), in process.
 *
 *   dfuzz block|frame SEED ITERS OUTDIR FILE...
 *
 * block: the seeds are blocks liblz4 makes of each FILE (fast at accelerations 1 and 9,
 * HC at levels 3 and 12); frame: each FILE is a frame file (.lz4). Each iteration takes
 * a seed, mutates a copy (bit flips, byte overwrites, inserts, deletes, truncation,
 * splices of two seeds, and LZ4-aware ones: a token's length nibble set to 15 followed
 * by runs of 255, an offset set to 0, to 0xFFFF or past the output so far, a frame
 * header byte or block size changed; frame seeds also come without their checksums, and
 * after a mutation the header checksum is sometimes recomputed, so that mutations reach
 * the descriptor's checks and the blocks), and decodes it with Clever and with liblz4
 * (LZ4_decompress_safe; for frames LZ4F_decompress over the whole input) at the same
 * capacities: the seed's content size and four times that plus 1 KiB.
 *
 * The verdicts must agree: both fail, or both succeed with identical bytes. Inputs only
 * Clever rejects are `stricter`, written to OUTDIR/stricter-N-CAP.bin; each must be a
 * block or frame with an offset of 0 (the block format calls it invalid; liblz4 decodes
 * it as zero bytes), which tests/c/triage.c checks with Clever's internal error codes.
 * An input Clever accepts and liblz4 rejects, or decodes differently, is WRONG
 * (OUTDIR/wrong-N.bin; exit 1). lz4_flex's verdicts (both modes) are counted, not gated:
 * its rules for a block's end differ from liblz4's.
 *
 * Clever's decoder must never crash: run this under ASan/UBSan too. Before each call to
 * a reference decoder the input is kept, and a crash or abort there writes it to
 * OUTDIR/reference-crash.bin (a suspected bug in liblz4 or lz4_flex: see README,
 * responsible disclosure).
 */
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <lz4.h>
#include <lz4hc.h>
#include <lz4frame.h>
#include "clever_lz4.h"
#include "lz4flex.h"

static uint64_t rs;
static uint64_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }

static uint8_t *slurp(const char *path, size_t *n) {
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  long len = ftell(f);
  fseek(f, 0, SEEK_SET);
  uint8_t *b = malloc(len > 0 ? (size_t)len : 1);
  if (len > 0 && fread(b, 1, (size_t)len, f) != (size_t)len) { fclose(f); free(b); return NULL; }
  fclose(f);
  *n = (size_t)len;
  return b;
}

/* the input a reference decoder is working on, saved if it crashes */
static char crash_path[4096];
static const uint8_t *cur_in;
static size_t cur_n;
static volatile int in_reference;
static void on_crash(int sig) {
  if (in_reference && cur_in) {
    int fd = open(crash_path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd >= 0) { ssize_t w = write(fd, cur_in, cur_n); (void)w; close(fd); }
    const char msg[] = "dfuzz: a reference decoder crashed; input saved to reference-crash.bin\n";
    ssize_t w = write(2, msg, sizeof msg - 1); (void)w;
  }
  signal(sig, SIG_DFL);
  raise(sig);
}

static long lz4f_dec(const uint8_t *z, size_t zn, uint8_t *out, size_t cap) {
  LZ4F_dctx *d;
  if (LZ4F_isError(LZ4F_createDecompressionContext(&d, LZ4F_VERSION))) return -1;
  size_t ip = 0, op = 0, hint = 0;
  while (ip < zn) {
    size_t sn = zn - ip, dn = cap - op;
    hint = LZ4F_decompress(d, out + op, &dn, z + ip, &sn, NULL);
    if (LZ4F_isError(hint)) { LZ4F_freeDecompressionContext(d); return -1; }
    ip += sn;
    op += dn;
    if (sn == 0 && dn == 0) break;
  }
  LZ4F_freeDecompressionContext(d);
  return (ip == zn && hint == 0) ? (long)op : -1;
}

typedef struct { uint8_t *b; size_t n; size_t content; } seed_t;

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* the frame at z[0..] (one, as the corpus frames are) rewritten without its block and
 * content checksums (flags cleared, header checksum recomputed), so that mutations reach
 * the blocks: its new size, or 0 when z is not a single plain frame */
static size_t strip_checksums(const uint8_t *z, size_t zn, uint8_t *out) {
  if (zn < 7 || le32(z) != 0x184D2204u) return 0;
  uint8_t flg = z[4];
  size_t hs = 7 + ((flg & 8) ? 8 : 0) + ((flg & 1) ? 4 : 0), crc = (flg & 16) ? 4 : 0;
  if (hs > zn) return 0;
  memcpy(out, z, hs);
  out[4] = flg & (uint8_t)~0x14;
  out[hs - 1] = (uint8_t)(clever_lz4_xxh32(out + 4, hs - 5, 0) >> 8);
  size_t ip = hs, op = hs;
  while (ip + 4 <= zn) {
    uint32_t bh = le32(z + ip), size = bh & 0x7FFFFFFFu;
    if (bh == 0) { memcpy(out + op, z + ip, 4); return op + 4; }
    if (ip + 4 + size + crc > zn) return 0;
    memcpy(out + op, z + ip, 4 + size);
    op += 4 + size;
    ip += 4 + size + crc;
  }
  return 0;
}

/* the header checksum of the frame at m[0..], recomputed after its header was mutated */
static void fix_header_checksum(uint8_t *m, size_t n) {
  if (n < 7 || le32(m) != 0x184D2204u) return;
  size_t hs = 7 + ((m[4] & 8) ? 8 : 0) + ((m[4] & 1) ? 4 : 0);
  if (hs <= n) m[hs - 1] = (uint8_t)(clever_lz4_xxh32(m + 4, hs - 5, 0) >> 8);
}

/* LZ4-aware mutations of a block: positions of tokens are guessed by walking the block */
static void mutate_block_fields(uint8_t *m, size_t n) {
  size_t i = 0, k = 0, target = (size_t)(rnd() % 64);
  while (i < n && k < target) {
    unsigned t = m[i++];
    size_t ll = t >> 4;
    if (ll == 15) { unsigned s; do { if (i >= n) return; s = m[i++]; ll += s; } while (s == 255); }
    i += ll;
    if (i + 2 > n) return;
    i += 2;
    if ((t & 15) == 15) { unsigned s; do { if (i >= n) return; s = m[i++]; } while (s == 255); }
    k++;
  }
  if (i >= n) return;
  /* i is a token */
  switch (rnd() % 5) {
  case 0: m[i] |= 0xF0; if (i + 1 < n) m[i + 1] = 255; if (i + 2 < n) m[i + 2] = 255; break;   /* huge literal length */
  case 1: m[i] |= 0x0F; break;                                                                 /* long match length */
  default: {
    size_t ll = m[i] >> 4, j = i + 1;
    if (ll == 15) { unsigned s; do { if (j >= n) return; s = m[j++]; ll += s; } while (s == 255); }
    j += ll;
    if (j + 2 > n) return;
    uint16_t o = (rnd() % 3 == 0) ? 0 : (rnd() % 2 ? 0xFFFF : (uint16_t)(rnd() & 0xFFFF));
    m[j] = (uint8_t)o;
    m[j + 1] = (uint8_t)(o >> 8);
  }
  }
}

int main(int argc, char **argv) {
  if (argc < 6) { fprintf(stderr, "usage: dfuzz block|frame SEED ITERS OUTDIR FILE...\n"); return 2; }
  int frame = !strcmp(argv[1], "frame");
  rs = strtoull(argv[2], 0, 10) * 0x9E3779B97F4A7C15ull + 1;
  long iters = atol(argv[3]);
  const char *outdir = argv[4];
  snprintf(crash_path, sizeof crash_path, "%s/reference-crash.bin", outdir);
  signal(SIGSEGV, on_crash); signal(SIGBUS, on_crash); signal(SIGABRT, on_crash); signal(SIGILL, on_crash);
  int nfiles = argc - 5, ns = 0;
  seed_t *seeds = calloc((size_t)nfiles * 4 + 1, sizeof *seeds);   /* 4 per file at most (blocks; frames: 2) */
  void *st = malloc((size_t)LZ4_sizeofState()), *sthc = malloc((size_t)LZ4_sizeofStateHC());
  for (int i = 0; i < nfiles; i++) {
    size_t n;
    uint8_t *b = slurp(argv[5 + i], &n);
    if (!b) { fprintf(stderr, "cannot read %s\n", argv[5 + i]); return 2; }
    if (frame) {
      uint8_t *tmp = malloc(64 << 20);
      long c = lz4f_dec(b, n, tmp, 64 << 20);
      free(tmp);
      seeds[ns].b = b; seeds[ns].n = n; seeds[ns].content = c >= 0 ? (size_t)c : (1 << 20);
      ns++;
      uint8_t *st2 = malloc(n + 1);
      size_t sn = strip_checksums(b, n, st2);
      if (sn) { seeds[ns] = seeds[ns - 1]; seeds[ns].b = st2; seeds[ns].n = sn; ns++; } else free(st2);
    } else {
      int bound = LZ4_compressBound((int)n);
      for (int k = 0; k < 4; k++) {
        uint8_t *z = malloc((size_t)bound + 1);
        int zn = k == 0 ? LZ4_compress_fast_extState(st, (char *)b, (char *)z, (int)n, bound, 1)
               : k == 1 ? LZ4_compress_fast_extState(st, (char *)b, (char *)z, (int)n, bound, 9)
               : LZ4_compress_HC_extStateHC(sthc, (char *)b, (char *)z, (int)n, bound, k == 2 ? 3 : 12);
        seeds[ns].b = z; seeds[ns].n = (size_t)zn; seeds[ns].content = n;
        ns++;
      }
      free(b);
    }
  }
  long ok = 0, rej = 0, stricter = 0, wrong = 0, saved = 0;
  long flexAgree = 0, flexDiff = 0, flexuAgree = 0, flexuDiff = 0;
  for (long it = 0; it < iters; it++) {
    seed_t *s = &seeds[rnd() % (uint64_t)ns];
    size_t n = s->n, cap = n * 2 + 64;
    uint8_t *m = malloc(cap + 64);
    memcpy(m, s->b, n);
    int kinds = 1 + (int)(rnd() % 3);
    for (int k = 0; k < kinds; k++) {
      uint64_t op = rnd() % 11;
      size_t at = n ? (size_t)(rnd() % n) : 0;
      if (op <= 2 && n) m[at] ^= (uint8_t)(1u << (rnd() % 8));
      else if (op == 3 && n) m[at] = (uint8_t)rnd();
      else if (op == 4 && n > 1) n = 1 + (size_t)(rnd() % (n - 1));
      else if (op == 5 && n + 8 < cap) {
        size_t k2 = 1 + (size_t)(rnd() % 8);
        memmove(m + at + k2, m + at, n - at);
        for (size_t j = 0; j < k2; j++) m[at + j] = (uint8_t)rnd();
        n += k2;
      } else if (op == 6 && n > 2) {
        size_t k2 = 1 + (size_t)(rnd() % (n - at < 8 ? n - at : 8));
        if (at + k2 <= n) { memmove(m + at, m + at + k2, n - at - k2); n -= k2; }
      } else if (op == 7) {
        seed_t *o = &seeds[rnd() % (uint64_t)ns];           /* splice: a prefix, then another seed's tail */
        size_t cut = o->n ? (size_t)(rnd() % o->n) : 0, keep = at;
        size_t tail = o->n - cut;
        if (keep + tail <= cap) { memcpy(m + keep, o->b + cut, tail); n = keep + tail; }
      } else if (op == 8 && !frame) mutate_block_fields(m, n);
      else if (op == 8 && frame && n > 11 && le32(m) == 0x184D2204u) {
        /* the token fields of the frame's k-th compressed block */
        size_t at2 = 7 + ((m[4] & 8) ? 8 : 0) + ((m[4] & 1) ? 4 : 0), crc = (m[4] & 16) ? 4 : 0;
        for (uint64_t k = rnd() % 4; at2 + 4 <= n; k--) {
          uint32_t bh = le32(m + at2), size = bh & 0x7FFFFFFFu;
          if (bh == 0 || at2 + 4 + size > n) break;
          if (k == 0) { if (!(bh & 0x80000000u)) mutate_block_fields(m + at2 + 4, size); break; }
          at2 += 4 + size + crc;
        }
      }
      else if (op == 9 && frame && n > 6) m[4 + rnd() % 3] = (uint8_t)rnd();   /* FLG, BD, a header byte */
      else if (op == 10 && frame && n > 11) {                                   /* a block size */
        size_t hs = 7 + ((m[4] & 8) ? 8 : 0) + ((m[4] & 1) ? 4 : 0);
        if (hs + 4 <= n) { uint32_t v = (uint32_t)rnd(); if (rnd() % 2) v &= 0x803FFFFF; memcpy(m + hs, &v, 4); }
      }
    }
    if (frame && rnd() % 3 == 0) fix_header_checksum(m, n);
    for (int big = 0; big < 2; big++) {
      size_t room = big ? s->content * 4 + 1024 : s->content;
      if (frame && !big) room = s->content;   /* frames: LZ4F decodes in place only with room; see fcheck */
      uint8_t *a = malloc(room ? room : 1), *b = malloc(room ? room : 1), *c = malloc(room ? room : 1);
      long r;
      uint64_t cv;
      cur_in = m; cur_n = n;
      in_reference = 1;
      if (frame) {
        uint8_t *wide = malloc(room + (4 << 20));
        r = lz4f_dec(m, n, wide, room + (4 << 20));     /* in place: room for every block */
        if (r > (long)room) r = -1;                      /* did not fit the capacity */
        if (r >= 0) memcpy(a, wide, (size_t)r);
        free(wide);
      } else {
        r = LZ4_decompress_safe((const char *)m, (char *)a, (int)n, (int)room);
      }
      int64_t fr = frame ? lz4flex_frame_decompress(m, n, c, room) : lz4flex_decompress(m, n, c, room);
      int64_t fu = frame ? lz4flexu_frame_decompress(m, n, c, room) : lz4flexu_decompress(m, n, c, room);
      in_reference = 0;
      cv = frame ? clever_lz4f_decompress(b, room, m, n) : clever_lz4_decompress_safe(m, n, b, room);
      int ea = r < 0, eb = clever_lz4_is_error(cv);
      int agree = (ea && eb) || (!ea && !eb && (uint64_t)r == cv && memcmp(a, b, (size_t)r) == 0);
      if (agree) { if (ea) rej++; else ok++; }
      else {
        int isStricter = !ea && eb;
        if (isStricter) stricter++; else wrong++;
        if (saved < 4000) {
          char path[4096];
          if (isStricter) snprintf(path, sizeof path, "%s/stricter-%ld-%zu.bin", outdir, saved++, room);
          else snprintf(path, sizeof path, "%s/wrong-%ld-%zu.bin", outdir, saved++, room);
          FILE *o = fopen(path, "wb");
          if (o) { fwrite(m, 1, n, o); fclose(o); }
          if (!isStricter) printf("%s: liblz4 %ld, clever %s %llu\n", path, r, eb ? "error" : "ok", (unsigned long long)cv);
        }
      }
      int fa = (fr < 0) == ea && (ea || fr == r);
      if (fa) flexAgree++; else flexDiff++;
      int fua = (fu < 0) == ea && (ea || fu == r);
      if (fua) flexuAgree++; else flexuDiff++;
      free(a); free(b); free(c);
    }
    free(m);
  }
  printf("%s: %ld runs: %ld decoded identically, %ld rejected by both, %ld clever stricter, %ld wrong; "
         "lz4_flex agrees with liblz4 on %ld, differs on %ld (unsafe mode: %ld, %ld)\n",
         argv[1], iters * 2, ok, rej, stricter, wrong, flexAgree, flexDiff, flexuAgree, flexuDiff);
  return wrong != 0;
}
