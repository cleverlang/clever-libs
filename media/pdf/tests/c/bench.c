// Benchmark driver over the exports (the workloads of a page count / split / merge / save CLI):
//   bench OP REPS OUT FILE...
// OP: count | info | fonts | rewrite0 | rewrite1 | rewrite3 | assemble0:N | assemble1:N (the
// first N pages of every FILE into one document, flag 0 or 1: a split or a merge). The last result is written to OUT ("-": nowhere).
// Prints the best and median time per call (and on Linux the instructions per call); run with REPS 1 under `/usr/bin/time -l` or
// `perf stat` for instruction counts and peak memory.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "pdf.h"
#ifdef __linux__
#include <linux/perf_event.h>
#include <sys/syscall.h>
#include <unistd.h>
static int perfOpen(void) {   // this process's user-space instructions, when the kernel allows it
  struct perf_event_attr a; memset(&a, 0, sizeof a); a.size = sizeof a; a.type = PERF_TYPE_HARDWARE;
  a.config = PERF_COUNT_HW_INSTRUCTIONS; a.exclude_kernel = 1; a.exclude_hv = 1;
  return (int)syscall(SYS_perf_event_open, &a, 0, -1, -1, 0);
}
static double instrs(int fd) { uint64_t v = 0; if (fd < 0 || read(fd, &v, 8) != 8) return 0; return (double)v; }
#else
static int perfOpen(void) { return -1; }
static double instrs(int fd) { (void)fd; return 0; }
#endif

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static int cmp(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }
int main(int argc, char **argv) {
  if (argc < 5) { fprintf(stderr, "usage: bench OP REPS OUT FILE...\n"); return 2; }
  const char *op = argv[1]; int reps = atoi(argv[2]), nf = argc - 4; if (reps < 1) reps = 1;
  uint32_t *lens = malloc(nf * 4 + 4), *spec = NULL; unsigned char *all = NULL; size_t total = 0, ns = 0;
  for (int i = 0; i < nf; i++) {
    FILE *f = fopen(argv[4 + i], "rb"); if (!f) { perror(argv[4 + i]); return 2; }
    fseek(f, 0, SEEK_END); size_t n = ftell(f); rewind(f);
    all = realloc(all, total + n + 1); if (fread(all + total, 1, n, f) != n) return 2; fclose(f);
    lens[i] = (uint32_t)n; total += n;
  }
  const uint8_t *pw = (const uint8_t *)"";
  int asmb = !strncmp(op, "assemble", 8) && op[8] && op[9] == ':';
  if (asmb) {
    uint64_t pc = strtoull(op + 10, 0, 10);
    for (int i = 0; i < nf; i++) {
      spec = realloc(spec, (ns + pc) * 12 + 12);
      for (uint64_t p = 0; p < pc; p++, ns++) { spec[3 * ns] = i + 1; spec[3 * ns + 1] = (uint32_t)p; spec[3 * ns + 2] = 0; }
    }
  }
  double *t = malloc(reps * sizeof *t);
  int fd = perfOpen(); double i0 = instrs(fd);
  for (int r = 0; r < reps; r++) {
    clv_block *b = NULL; uint64_t c = 0;
    double t0 = now();
    if (!strcmp(op, "count")) c = pdf_page_count(all, total, pw, 0);
    else if (!strcmp(op, "info")) b = pdf_info(all, total, pw, 0);
    else if (!strcmp(op, "fonts")) b = pdf_fonts(all, total, pw, 0);
    else if (!strncmp(op, "rewrite", 7)) b = pdf_rewrite(all, total, pw, 0, (uint32_t)atoi(op + 7));
    else if (asmb) b = pdf_assemble(all, total, (uint8_t *)lens, nf * 4, (uint8_t *)spec, ns * 12, pw, 0, op[8] - '0');
    else return 2;
    t[r] = now() - t0;
    if (r == reps - 1) {
      if (!b) fprintf(stderr, "count %llu\n", (unsigned long long)c);
      else {
        fprintf(stderr, "bytes %llu\n", (unsigned long long)clv_bytes_len(b));
        if (strcmp(argv[3], "-")) { FILE *o = fopen(argv[3], "wb"); fwrite(clv_bytes_data(b), 1, clv_bytes_len(b), o); fclose(o); }
      }
    }
    if (b) clv_drop(b);
  }
  double ins = (instrs(fd) - i0) / reps / 1e6;
  qsort(t, reps, sizeof *t, cmp);
  printf("%s best %.3f ms median %.3f ms", op, t[0], t[reps / 2]);
  if (ins > 0) printf(" insn %.3f M", ins);
  printf("\n");
  return 0;
}
