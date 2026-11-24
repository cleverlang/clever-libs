#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

extern uint64_t bench_task_spawn(uint64_t n);
extern uint64_t bench_mpsc_1to1(uint64_t n);
extern uint64_t bench_mpsc_8to1(uint64_t total);
extern uint64_t bench_actor_rpc(uint64_t n);

static double now_sec(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

int main(int argc, char **argv) {
  if (argc < 3) {
    fprintf(stderr, "usage: clever_bench <bench> <n> [reps]\n");
    return 2;
  }
  const char *name = argv[1];
  uint64_t n = strtoull(argv[2], NULL, 10);
  int reps = argc >= 4 ? atoi(argv[3]) : 1;
  double best = 1e30;
  uint64_t checksum = 0;

  for (int r = 0; r < reps; r++) {
    double t0 = now_sec();
    if (strcmp(name, "task_spawn") == 0) {
      checksum = bench_task_spawn(n);
    } else if (strcmp(name, "mpsc_1to1") == 0) {
      checksum = bench_mpsc_1to1(n);
    } else if (strcmp(name, "mpsc_8to1") == 0) {
      checksum = bench_mpsc_8to1(n);
    } else if (strcmp(name, "actor_rpc") == 0) {
      checksum = bench_actor_rpc(n);
    } else {
      fprintf(stderr, "unknown bench: %s\n", name);
      return 2;
    }
    double dt = now_sec() - t0;
    if (dt < best) best = dt;
  }
  printf("%s %llu %llu %.6f\n", name, (unsigned long long)n, (unsigned long long)checksum, best);
  return 0;
}
