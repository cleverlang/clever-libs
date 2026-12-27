/* In-process benchmarks: Clever against liblz4 1.11.1 and lz4_flex 0.14.2 (its safe default
 * and its unsafe fastest mode), on the same buffers. bench/run.sh links liblz4 built from
 * source with -O3 -mcpu=native (bench/liblz4.sh) and the drop-in out/dist/clever_lz4.c.
 *
 *   bench MODE ROUNDS MS FILE...
 *
 *   dec     block decompression of FILE's liblz4 blocks (LZ4_compress_default, and
 *           LZ4_compress_HC at level 9): clever_lz4_decompress_safe, LZ4_decompress_safe,
 *           lz4_flex decompress_into (safe, unsafe), into an exact-size buffer
 *   fast    block compression at acceleration 1: clever_lz4_compress_fast_ws,
 *           LZ4_compress_fast_extState (identical bytes), lz4_flex compress_into (its own
 *           parser: its ratio is printed)
 *   hc      LZ4-HC at levels 3, 9 and 12 (12 on inputs up to 4 MiB):
 *           clever_lz4_compress_hc_ws, LZ4_compress_HC_extStateHC (identical bytes)
 *   fdec    frame decompression of LZ4F_compressFrame's frames of FILE (its defaults: 64
 *           KiB linked blocks; and the lz4 CLI's: 4 MiB independent blocks with the
 *           content checksum): clever_lz4f_decompress, LZ4F_decompress (one context
 *           reused, the whole input), lz4_flex's FrameDecoder (safe, unsafe)
 *   fenc    frame compression (64 KiB linked blocks, level 1; and level 9):
 *           clever_lz4f_compress_ws, LZ4F_compressFrame, lz4_flex's FrameEncoder (level 1)
 *
 * Each workload: every output is checked first (decoded bytes against the input;
 * compressed sizes against liblz4's where they must be equal). Then ROUNDS rounds; in each
 * the implementations take turns (the order rotates every round), each running back to
 * back for about MS milliseconds of thread CPU time (CLOCK_THREAD_CPUTIME_ID: the time
 * the benchmark thread ran), its time the mean per call. Prints per workload the median
 * MB/s of each (uncompressed bytes per second) and the medians of the per-round ratios
 * other / Clever time (above 1: Clever faster).
 */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/qos.h>
#include <time.h>
#include <lz4.h>
#include <lz4hc.h>
#include <lz4frame.h>
#include "clever_lz4.h"
#include "lz4flex.h"

static double now(void) {
  struct timespec t;
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
  return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}
static int cmpd(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
static double median(double *v, int n) { qsort(v, (size_t)n, sizeof *v, cmpd); return n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2; }

static uint8_t *slurp(const char *p, size_t *n) {
  FILE *f = fopen(p, "rb");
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

/* ---------------------------------------------------------------- the workloads */

enum { MAXIMPL = 4 };
typedef struct {
  const uint8_t *src; size_t n;        /* the input (uncompressed) */
  const uint8_t *z; size_t zn;         /* a compressed form */
  uint8_t *dst; size_t cap;            /* output buffer */
  uint8_t *ws; size_t wsz;             /* Clever's workspace */
  void *state;                         /* liblz4's state */
  LZ4F_dctx *dctx;
  LZ4F_cctx *cctx;
  int level;
  size_t lastSize;
} job_t;

typedef int (*impl_fn)(job_t *);       /* returns 0 on success, sets lastSize */

static int dec_clever(job_t *j) { uint64_t r = clever_lz4_decompress_safe(j->z, j->zn, j->dst, j->n); j->lastSize = (size_t)r; return clever_lz4_is_error(r) || r != j->n; }
static int dec_liblz4(job_t *j) { int r = LZ4_decompress_safe((const char *)j->z, (char *)j->dst, (int)j->zn, (int)j->n); j->lastSize = (size_t)r; return r != (int)j->n; }
static int dec_flex(job_t *j) { int64_t r = lz4flex_decompress(j->z, j->zn, j->dst, j->n); j->lastSize = (size_t)r; return r != (int64_t)j->n; }
static int dec_flexu(job_t *j) { int64_t r = lz4flexu_decompress(j->z, j->zn, j->dst, j->n); j->lastSize = (size_t)r; return r != (int64_t)j->n; }

static int fast_clever(job_t *j) { uint64_t r = clever_lz4_compress_fast_ws(j->src, j->n, j->dst, j->cap, 1, j->ws, j->wsz); j->lastSize = (size_t)r; return clever_lz4_is_error(r); }
static int fast_liblz4(job_t *j) { int r = LZ4_compress_fast_extState(j->state, (const char *)j->src, (char *)j->dst, (int)j->n, (int)j->cap, 1); j->lastSize = (size_t)r; return r <= 0; }
static int fast_flex(job_t *j) { int64_t r = lz4flex_compress(j->src, j->n, j->dst, j->cap); j->lastSize = (size_t)r; return r < 0; }
static int fast_flexu(job_t *j) { int64_t r = lz4flexu_compress(j->src, j->n, j->dst, j->cap); j->lastSize = (size_t)r; return r < 0; }

static int hc_clever(job_t *j) { uint64_t r = clever_lz4_compress_hc_ws(j->src, j->n, j->dst, j->cap, j->level, j->ws, j->wsz); j->lastSize = (size_t)r; return clever_lz4_is_error(r); }
static int hc_liblz4(job_t *j) { int r = LZ4_compress_HC_extStateHC(j->state, (const char *)j->src, (char *)j->dst, (int)j->n, (int)j->cap, j->level); j->lastSize = (size_t)r; return r <= 0; }

static int fdec_clever(job_t *j) { uint64_t r = clever_lz4f_decompress(j->dst, j->cap, j->z, j->zn); j->lastSize = (size_t)r; return clever_lz4_is_error(r) || r != j->n; }
static int fdec_liblz4(job_t *j) {
  size_t ip = 0, op = 0, hint = 1;
  LZ4F_resetDecompressionContext(j->dctx);
  while (ip < j->zn && hint != 0) {
    size_t sn = j->zn - ip, dn = j->cap - op;
    hint = LZ4F_decompress(j->dctx, j->dst + op, &dn, j->z + ip, &sn, NULL);
    if (LZ4F_isError(hint)) return 1;
    ip += sn; op += dn;
  }
  j->lastSize = op;
  return op != j->n;
}
static int fdec_flex(job_t *j) { int64_t r = lz4flex_frame_decompress(j->z, j->zn, j->dst, j->cap); j->lastSize = (size_t)r; return r != (int64_t)j->n; }
static int fdec_flexu(job_t *j) { int64_t r = lz4flexu_frame_decompress(j->z, j->zn, j->dst, j->cap); j->lastSize = (size_t)r; return r != (int64_t)j->n; }

static int fenc_clever(job_t *j) { uint64_t r = clever_lz4f_compress_ws(j->dst, j->cap, j->src, j->n, j->level, 4, 0, j->ws, j->wsz); j->lastSize = (size_t)r; return clever_lz4_is_error(r); }
static int fenc_liblz4(job_t *j) {
  LZ4F_preferences_t p;
  memset(&p, 0, sizeof p);
  p.compressionLevel = j->level;
  p.frameInfo.blockSizeID = LZ4F_max64KB;
  p.frameInfo.blockMode = LZ4F_blockLinked;
  size_t r = LZ4F_compressFrame_usingCDict(j->cctx, j->dst, j->cap, j->src, j->n, NULL, &p);
  j->lastSize = r;
  return LZ4F_isError(r);
}
static int fenc_flex(job_t *j) { int64_t r = lz4flex_frame_compress(j->src, j->n, j->dst, j->cap); j->lastSize = (size_t)r; return r < 0; }
static int fenc_flexu(job_t *j) { int64_t r = lz4flexu_frame_compress(j->src, j->n, j->dst, j->cap); j->lastSize = (size_t)r; return r < 0; }

static int rounds;
static double ms;

/* times impls[0..k) on j (impl 0 is Clever); verifies every impl's output before timing */
static void run(const char *what, const char *file, job_t *j, impl_fn *impls, const char **names, int k, int check_dec, const char *extra) {
  for (int i = 0; i < k; i++) {
    if (check_dec) memset(j->dst, 0xA5, j->n);
    if (impls[i](j)) { printf("%-34s %-14s %s: FAILED (check)\n", what, file, names[i]); return; }
    if (check_dec && (j->lastSize != j->n || memcmp(j->dst, j->src, j->n) != 0)) {
      printf("%-34s %-14s %s: FAILED (decoded bytes differ)\n", what, file, names[i]);
      return;
    }
  }
  double t[MAXIMPL][64], ratio[MAXIMPL][64];
  for (int rd = 0; rd < rounds; rd++) {
    double per[MAXIMPL];
    for (int s = 0; s < k; s++) {
      int i = (s + rd) % k;
      long calls = 0;
      double t0 = now(), t1;
      do { impls[i](j); calls++; t1 = now(); } while ((t1 - t0) * 1e3 < ms);
      per[i] = (t1 - t0) / (double)calls;
    }
    for (int i = 0; i < k; i++) { t[i][rd] = (double)j->n / per[i] / 1e6; ratio[i][rd] = per[i] / per[0]; }
  }
  printf("%-34s %-14s", what, file);
  for (int i = 0; i < k; i++) printf("  %s %7.0f", names[i], median(t[i], rounds));
  printf("  MB/s |");
  for (int i = 1; i < k; i++) printf(" %s/clever %.3f", names[i], median(ratio[i], rounds));
  printf("%s\n", extra ? extra : "");
  fflush(stdout);
}

int main(int argc, char **argv) {
  if (argc < 5) { fprintf(stderr, "usage: bench dec|fast|hc|fdec|fenc ROUNDS MS FILE...\n"); return 2; }
  pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
  const char *mode = argv[1];
  rounds = atoi(argv[2]);
  if (rounds > 64) rounds = 64;
  ms = atof(argv[3]);
  void *state = malloc((size_t)LZ4_sizeofState()), *statehc = malloc((size_t)LZ4_sizeofStateHC());
  LZ4F_dctx *dctx;
  LZ4F_cctx *cctx;
  LZ4F_createDecompressionContext(&dctx, LZ4F_VERSION);
  LZ4F_createCompressionContext(&cctx, LZ4F_VERSION);
  for (int a = 4; a < argc; a++) {
    size_t n;
    uint8_t *src = slurp(argv[a], &n);
    if (!src) { fprintf(stderr, "cannot read %s\n", argv[a]); return 2; }
    const char *file = strrchr(argv[a], '/') ? strrchr(argv[a], '/') + 1 : argv[a];
    size_t bound = (size_t)LZ4_compressBound((int)n) + n / 8 + 65536;   /* lz4_flex asks for more */
    uint8_t *z = malloc(bound), *dst = malloc(bound + n + 4096);
    job_t j = {src, n, z, 0, dst, bound, NULL, 0, state, dctx, cctx, 0, 0};
    char extra[256];
    if (!strcmp(mode, "dec")) {
      impl_fn impls[] = {dec_clever, dec_liblz4, dec_flex, dec_flexu};
      const char *names[] = {"clever", "liblz4", "lz4_flex", "lz4_flex-unsafe"};
      for (int hc = 0; hc < 2; hc++) {
        j.zn = hc ? (size_t)LZ4_compress_HC_extStateHC(statehc, (const char *)src, (char *)z, (int)n, (int)bound, 9)
                  : (size_t)LZ4_compress_fast_extState(state, (const char *)src, (char *)z, (int)n, (int)bound, 1);
        snprintf(extra, sizeof extra, "  ratio %.3f", (double)n / (double)j.zn);
        run(hc ? "decompress block (HC 9)" : "decompress block (fast)", file, &j, impls, names, 4, 1, extra);
      }
    } else if (!strcmp(mode, "fast")) {
      j.ws = malloc(clever_lz4_ws_size_fast()); j.wsz = clever_lz4_ws_size_fast();
      int zl = LZ4_compress_fast_extState(state, (const char *)src, (char *)z, (int)n, (int)bound, 1);
      uint64_t zc = clever_lz4_compress_fast_ws(src, n, dst, bound, 1, j.ws, j.wsz);
      if (zc != (uint64_t)zl || memcmp(z, dst, (size_t)zl)) { printf("compress fast %s: Clever's bytes differ from liblz4's\n", file); return 1; }
      int64_t zf = lz4flex_compress(src, n, dst, bound);
      uint8_t *chk = malloc(n);
      if (zf < 0 || LZ4_decompress_safe((const char *)dst, (char *)chk, (int)zf, (int)n) != (int)n || memcmp(chk, src, n)) { printf("compress fast %s: lz4_flex roundtrip failed\n", file); return 1; }
      int64_t zfu = lz4flexu_compress(src, n, dst, bound);
      if (zfu < 0 || LZ4_decompress_safe((const char *)dst, (char *)chk, (int)zfu, (int)n) != (int)n || memcmp(chk, src, n)) { printf("compress fast %s: lz4_flex-unsafe roundtrip failed\n", file); return 1; }
      free(chk);
      snprintf(extra, sizeof extra, "  ratio clever=liblz4 %.3f lz4_flex %.3f", (double)n / zl, (double)n / (double)zf);
      impl_fn impls[] = {fast_clever, fast_liblz4, fast_flex, fast_flexu};
      const char *names[] = {"clever", "liblz4", "lz4_flex", "lz4_flex-unsafe"};
      run("compress block (fast, accel 1)", file, &j, impls, names, 4, 0, extra);
      free(j.ws);
    } else if (!strcmp(mode, "hc")) {
      j.ws = malloc(clever_lz4_ws_size_hc()); j.wsz = clever_lz4_ws_size_hc(); j.state = statehc;
      static const int lv[] = {3, 9, 12};
      for (int k = 0; k < 3; k++) {
        if (lv[k] == 12 && n > (4u << 20)) continue;
        j.level = lv[k];
        int zl = LZ4_compress_HC_extStateHC(statehc, (const char *)src, (char *)z, (int)n, (int)bound, lv[k]);
        uint64_t zc = clever_lz4_compress_hc_ws(src, n, dst, bound, lv[k], j.ws, j.wsz);
        if (zc != (uint64_t)zl || memcmp(z, dst, (size_t)zl)) { printf("compress HC %d %s: Clever's bytes differ from liblz4's\n", lv[k], file); return 1; }
        snprintf(extra, sizeof extra, "  ratio %.3f", (double)n / zl);
        char what[64];
        snprintf(what, sizeof what, "compress block (HC %d)", lv[k]);
        impl_fn impls[] = {hc_clever, hc_liblz4};
        const char *names[] = {"clever", "liblz4"};
        run(what, file, &j, impls, names, 2, 0, extra);
      }
      free(j.ws);
    } else if (!strcmp(mode, "fdec")) {
      for (int cli = 0; cli < 2; cli++) {
        LZ4F_preferences_t p;
        memset(&p, 0, sizeof p);
        if (cli) { p.frameInfo.blockSizeID = LZ4F_max4MB; p.frameInfo.blockMode = LZ4F_blockIndependent; p.frameInfo.contentChecksumFlag = LZ4F_contentChecksumEnabled; }
        size_t fb = LZ4F_compressFrameBound(n, &p);
        uint8_t *fz = malloc(fb);
        j.z = fz;
        j.zn = LZ4F_compressFrame(fz, fb, src, n, &p);
        j.cap = n;
        snprintf(extra, sizeof extra, "  ratio %.3f", (double)n / (double)j.zn);
        impl_fn impls[] = {fdec_clever, fdec_liblz4, fdec_flex, fdec_flexu};
        const char *names[] = {"clever", "liblz4", "lz4_flex", "lz4_flex-unsafe"};
        run(cli ? "decompress frame (4M indep, xxh32)" : "decompress frame (64K linked)", file, &j, impls, names, 4, 1, extra);
        free(fz);
        j.z = z;
        j.cap = bound;
      }
    } else if (!strcmp(mode, "fenc")) {
      for (int k = 0; k < 2; k++) {
        j.level = k ? 9 : 1;
        j.wsz = clever_lz4f_ws_size(j.level);
        j.ws = malloc(j.wsz);
        j.cap = clever_lz4f_compress_bound(n, 4, 0) + 4096;
        uint8_t *big = malloc(j.cap + bound), *ref = malloc(j.cap + bound);
        j.dst = big;
        if (fenc_clever(&j)) { printf("compress frame L%d %s: clever failed\n", j.level, file); return 1; }
        size_t c = j.lastSize;
        memcpy(ref, big, c);
        if (fenc_liblz4(&j)) { printf("compress frame L%d %s: liblz4 failed\n", j.level, file); return 1; }
        size_t l = j.lastSize;
        if (c != l || memcmp(ref, big, c)) { printf("compress frame L%d %s: Clever's bytes differ from liblz4's\n", j.level, file); return 1; }
        free(ref);
        if (k == 0) {
          uint8_t *chk = malloc(n);
          if (fenc_flex(&j) || clever_lz4f_decompress(chk, n, big, j.lastSize) != n || memcmp(chk, src, n)) { printf("compress frame L1 %s: lz4_flex roundtrip failed\n", file); return 1; }
          size_t fl = j.lastSize;
          if (fenc_flexu(&j) || clever_lz4f_decompress(chk, n, big, j.lastSize) != n || memcmp(chk, src, n)) { printf("compress frame L1 %s: lz4_flex-unsafe roundtrip failed\n", file); return 1; }
          free(chk);
          snprintf(extra, sizeof extra, "  sizes clever %zu liblz4 %zu lz4_flex %zu", c, l, fl);
          impl_fn impls[] = {fenc_clever, fenc_liblz4, fenc_flex, fenc_flexu};
          const char *names[] = {"clever", "liblz4", "lz4_flex", "lz4_flex-unsafe"};
          run("compress frame (64K linked, L1)", file, &j, impls, names, 4, 0, extra);
        } else {
          snprintf(extra, sizeof extra, "  sizes clever %zu liblz4 %zu", c, l);
          impl_fn impls[] = {fenc_clever, fenc_liblz4};
          const char *names[] = {"clever", "liblz4"};
          run("compress frame (64K linked, L9)", file, &j, impls, names, 2, 0, extra);
        }
        free(big);
        free(j.ws);
        j.dst = dst;
        j.cap = bound;
      }
    } else { fprintf(stderr, "unknown mode %s\n", mode); return 2; }
    free(src); free(z); free(dst);
  }
  LZ4F_freeCompressionContext(cctx);
  LZ4F_freeDecompressionContext(dctx);
  free(state); free(statehc);
  return 0;
}
