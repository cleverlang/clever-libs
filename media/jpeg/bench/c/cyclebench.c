// cyclebench: retired instructions and cycles per call (macOS proc_pid_rusage, Linux
// perf_event_open, or nanoseconds in both columns where there is no PMU), in process:
// a base build of Clever (exports renamed base_*), the current build, and libjpeg-turbo.
// Counters, unlike wall time, are usable on a busy machine: the MINIMUM over the rounds is
// reported, and the three codecs alternate within a round. Outputs are compared first.
//
//   cyclebench dec|enc ROUNDS MS FILE...      (enc: quality 85, the image's own sampling)
//
// bench/ab.sh builds and runs it.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <libproc.h>
#include <sys/resource.h>
#else
#include <linux/perf_event.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#endif
#include <jpeglib.h>
#include "clever_jpeg.h"
uint64_t base_jpeg_decode(uint8_t *, uint64_t, const uint8_t *, uint64_t, uint32_t, uint8_t *, uint64_t);
uint64_t base_jpeg_encode(uint8_t *, uint64_t, const uint8_t *, uint64_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint8_t *, uint64_t);
uint64_t base_jpeg_decode_ws_size(const uint8_t *, uint64_t);
uint64_t base_jpeg_encode_ws_size(uint32_t, uint32_t, uint32_t, uint32_t);

typedef struct { double ins, cyc; } cnt;
#ifdef __APPLE__
static cnt counters(void) { struct rusage_info_v4 r; proc_pid_rusage(getpid(), RUSAGE_INFO_V4, (rusage_info_t *)&r); return (cnt){ r.ri_instructions, r.ri_cycles }; }
#else
static int perf_open(uint64_t cfg) {
  struct perf_event_attr a; memset(&a, 0, sizeof a);
  a.type = PERF_TYPE_HARDWARE; a.size = sizeof a; a.config = cfg; a.exclude_kernel = 1; a.exclude_hv = 1;
  int fd = syscall(SYS_perf_event_open, &a, 0, -1, -1, 0); return fd < 0 ? -2 : fd;
}
static cnt counters(void) {
  static int fi = -1, fc = -1; uint64_t i = 0, c = 0;
  if (fi < 0) { fi = perf_open(PERF_COUNT_HW_INSTRUCTIONS); fc = perf_open(PERF_COUNT_HW_CPU_CYCLES); }
  if (fi == -2 || fc == -2) { // no PMU (a virtual machine): nanoseconds in place of cycles
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (cnt){ t.tv_sec * 1e9 + t.tv_nsec, t.tv_sec * 1e9 + t.tv_nsec };
  }
  if (read(fi, &i, 8) != 8 || read(fc, &c, 8) != 8) exit(3); return (cnt){ i, c };
}
#endif
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec * 1e-6; }

static size_t turbo_dec(const uint8_t *src, size_t n, uint8_t *dst, int gray) {
  struct jpeg_decompress_struct c; struct jpeg_error_mgr e;
  c.err = jpeg_std_error(&e); jpeg_create_decompress(&c); jpeg_mem_src(&c, src, n); jpeg_read_header(&c, TRUE);
  c.out_color_space = gray ? JCS_GRAYSCALE : JCS_RGB; jpeg_start_decompress(&c);
  size_t rb = (size_t)c.output_width * (gray ? 1 : 3);
  while (c.output_scanline < c.output_height) {
    JSAMPROW rows[4]; for (int i = 0; i < 4; i++) rows[i] = dst + (size_t)(c.output_scanline + i) * rb;
    unsigned left = c.output_height - c.output_scanline; jpeg_read_scanlines(&c, rows, left < 4 ? left : 4);
  }
  size_t out = rb * c.output_height; jpeg_finish_decompress(&c); jpeg_destroy_decompress(&c); return out;
}
static size_t turbo_enc(uint8_t *dst, size_t cap, const uint8_t *px, unsigned w, unsigned h, int gray, int sub) {
  struct jpeg_compress_struct c; struct jpeg_error_mgr e; unsigned char *out = dst; unsigned long on = cap;
  c.err = jpeg_std_error(&e); jpeg_create_compress(&c); jpeg_mem_dest(&c, &out, &on);
  c.image_width = w; c.image_height = h; c.input_components = gray ? 1 : 3; c.in_color_space = gray ? JCS_GRAYSCALE : JCS_RGB;
  jpeg_set_defaults(&c); jpeg_set_quality(&c, 85, TRUE);
  if (!gray) { c.comp_info[0].h_samp_factor = sub ? 2 : 1; c.comp_info[0].v_samp_factor = sub == 2 ? 2 : 1; }
  jpeg_start_compress(&c, TRUE); size_t rb = (size_t)w * (gray ? 1 : 3);
  while (c.next_scanline < h) { JSAMPROW rows[16]; unsigned k = 0; for (; k < 16 && c.next_scanline + k < h; k++) rows[k] = (JSAMPROW)(px + (size_t)(c.next_scanline + k) * rb); jpeg_write_scanlines(&c, rows, k); }
  jpeg_finish_compress(&c); jpeg_destroy_compress(&c); return on;
}
int main(int argc, char **argv) {
  if (argc < 5) { fprintf(stderr, "usage: cyclebench dec|enc ROUNDS MS FILE...\n"); return 2; }
  int enc = argv[1][0] == 'e', rounds = atoi(argv[2]), files = 0; double ms = atof(argv[3]), gb = 0, gt = 0, gi = 0;
  printf("%-30s %27s   %27s\n", enc ? "encode q85" : "decode", "insn/px base  now  turbo", "cyc/px base  now  turbo");
  for (int a = 4; a < argc; a++) {
    FILE *f = fopen(argv[a], "rb"); if (!f) continue;
    fseek(f, 0, SEEK_END); size_t n = ftell(f); rewind(f); uint8_t *src = malloc(n); if (fread(src, 1, n, f) != n) return 1; fclose(f);
    uint8_t info[64]; if (clever_jpeg_is_error(clever_jpeg_info(src, n, info, 64))) { printf("skip %s\n", argv[a]); continue; }
    uint64_t w, h, nc, mh, mv; memcpy(&w, info, 8); memcpy(&h, info + 8, 8); memcpy(&nc, info + 16, 8); memcpy(&mh, info + 32, 8); memcpy(&mv, info + 40, 8);
    int gray = nc == 1, sub = mh == 2 ? (mv == 2 ? 2 : 1) : 0; uint32_t fmt = gray ? 2 : 0;
    size_t pn = w * h * (gray ? 1 : 3), cap = clever_jpeg_encode_bound(w, h, fmt, sub) + 65536; if (cap < pn) cap = pn;
    uint64_t wb = enc ? base_jpeg_encode_ws_size(w, h, fmt, sub) : base_jpeg_decode_ws_size(src, n);
    uint64_t wc = enc ? clever_jpeg_encode_ws_size(w, h, fmt, sub) : clever_jpeg_decode_ws_size(src, n);
    uint8_t *px = malloc(pn), *o[3] = { malloc(cap), malloc(cap), malloc(cap) }, *ws[2] = { malloc(wb), malloc(wc) }; size_t r[3] = { 0 };
    turbo_dec(src, n, px, gray);
    cnt best[3] = { { 1e300, 1e300 }, { 1e300, 1e300 }, { 1e300, 1e300 } };
    for (int q = -1; q < rounds; q++) for (int k = 0; k < 3; k++) {
      int d = (k + q + 3) % 3, it = 0; double t0 = now(); cnt c0 = counters();
      do {
        if (enc) r[d] = d == 0 ? base_jpeg_encode(o[0], cap, px, pn, w, h, fmt, 85, sub, 0, ws[0], wb) : d == 1 ? clever_jpeg_encode(o[1], cap, px, pn, w, h, fmt, 85, sub, 0, ws[1], wc) : turbo_enc(o[2], cap, px, w, h, gray, sub);
        else r[d] = d == 0 ? base_jpeg_decode(o[0], pn, src, n, fmt, ws[0], wb) : d == 1 ? clever_jpeg_decode(o[1], pn, src, n, fmt, ws[1], wc) : turbo_dec(src, n, o[2], gray);
        it++;
      } while (now() - t0 < ms);
      cnt c1 = counters(); double i = (c1.ins - c0.ins) / it, c = (c1.cyc - c0.cyc) / it;
      if (q >= 0) { if (i < best[d].ins) best[d].ins = i; if (c < best[d].cyc) best[d].cyc = c; }
    }
    if (r[0] != r[2] || r[1] != r[2] || memcmp(o[0], o[2], r[2]) || memcmp(o[1], o[2], r[2])) { printf("FAIL %s: outputs differ\n", argv[a]); return 1; }
    double p = (double)w * h; char *b = strrchr(argv[a], '/'); b = b ? b + 1 : argv[a];
    printf("%-30.30s %8.2f %8.2f %8.2f   %8.3f %8.3f %8.3f   vs base %.3fx  vs turbo %.3fx\n", b, best[0].ins / p, best[1].ins / p, best[2].ins / p, best[0].cyc / p, best[1].cyc / p, best[2].cyc / p, best[0].cyc / best[1].cyc, best[2].cyc / best[1].cyc);
    fflush(stdout); gb += log(best[0].cyc / best[1].cyc); gt += log(best[2].cyc / best[1].cyc); gi += log(best[0].ins / best[1].ins); files++;
    free(src); free(px); for (int k = 0; k < 3; k++) free(o[k]); free(ws[0]); free(ws[1]);
  }
  if (files) printf("geomean, %d images: cycles %.3fx vs base, %.3fx vs turbo; instructions %.3fx vs base\n", files, exp(gb / files), exp(gt / files), exp(gi / files));
  return 0;
}
