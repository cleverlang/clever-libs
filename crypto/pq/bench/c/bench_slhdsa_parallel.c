/*
 * Build with the current unified kernels and fastslhdsa checkout ($F):
 * mkdir -p out
 * CLEVER_TV=strict tools/clever.sh c src/api.clvr --require-noabort -o out/slh.c
 * clang -O3 -mcpu=native -w -c out/slh.c -o out/slh.o
 * clang -std=c11 -O3 -Wall -Wextra -Werror -pthread -Ibindings/c -Iinclude \
 *   -I"$F/zig-out/include" bindings/c/clever_pq_signer.c bench/c/bench_slhdsa_parallel.c \
 *   out/slh.o "$F/zig-out/lib/libfastslhdsa.a" -o out/bench_parallel
 * Add -DCLEVER_SLHDSA_BENCH_PROFILE to both sources for one phase breakdown per
 * warm Clever signature. Use a separate uninstrumented binary for paired results.
 */
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE
#endif
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "clever_pq_signer.h"
#include "fastslhdsa.h"
#ifdef CLEVER_SLHDSA_BENCH_PROFILE
#include "clever_pq_signer_jobs.h"
#include <stdatomic.h>
#endif

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

enum { MESSAGES = 4, MSG_BYTES = 64, MAX_ROUNDS = 101, BOOTSTRAPS = 2000 };
static const char *const tags[] = {
  NULL, "sha2_128s", "sha2_128f", "sha2_192s", "sha2_192f", "sha2_256s", "sha2_256f",
  "shake_128s", "shake_128f", "shake_192s", "shake_192f", "shake_256s", "shake_256f"
};

typedef struct {
  uint8_t set, msg[MESSAGES][MSG_BYTES], pk[FASTSLHDSA_PUBLIC_KEY_BYTES_MAX];
  uint8_t sk[FASTSLHDSA_SECRET_KEY_BYTES_MAX];
  size_t pk_len, sk_len, sig_len;
  uint8_t *refs, *buf;
} Corpus;

typedef struct {
  Signer *clever;
  void *fast;
  unsigned threads, layers;
} Pair;

static void fail(const Corpus *c, const Pair *p, const char *what, int status, unsigned msg) {
  fprintf(stderr, "%s T=%u L=%u message=%u: %s (%d)\n", tags[c->set], p->threads, p->layers, msg, what, status);
  exit(EXIT_FAILURE);
}

static void *allocate(size_t bytes) {
  void *p = malloc(bytes);
  if (!p) { perror("malloc"); exit(EXIT_FAILURE); }
  return p;
}

static uint64_t now_ns(void) {
  struct timespec t;
#ifdef CLOCK_MONOTONIC_RAW
  const clockid_t clock_id = CLOCK_MONOTONIC_RAW;
#else
  const clockid_t clock_id = CLOCK_MONOTONIC;
#endif
  if (clock_gettime(clock_id, &t)) { perror("clock_gettime"); exit(EXIT_FAILURE); }
  return (uint64_t)t.tv_sec * UINT64_C(1000000000) + (uint64_t)t.tv_nsec;
}

static double elapsed_ms(uint64_t start) {
  return (double)(now_ns() - start) / 1e6;
}

#ifdef CLEVER_SLHDSA_BENCH_PROFILE
/* One slot per logical job. Only its owner writes it, and dispatch joins all
 * job writes before the caller reads the slots. Worker 0 is the caller. */
enum { MAX_JOB_SLOTS = 1120, MAX_PARTICIPANTS = 18 };
typedef struct {
  _Alignas(128) uint64_t start;
  uint64_t end;
  unsigned worker;
} JobTime;
static JobTime job_time[4][MAX_JOB_SLOTS];
static atomic_uint workers;
static _Thread_local unsigned worker_id;
static uint64_t stamp[SLH_EVENT_COUNT];

void slh_bench_worker(void) {
  worker_id = 1 + atomic_fetch_add_explicit(&workers, 1, memory_order_relaxed);
  if (worker_id >= MAX_PARTICIPANTS) abort();
}

void slh_bench_mark(enum SlhBenchEvent event) { stamp[event] = now_ns(); }

void slh_bench_job(enum SlhBenchJob kind, unsigned id, bool begin) {
  if (id >= MAX_JOB_SLOTS) abort();
  JobTime *t = &job_time[kind][id];
  if (begin) {
    t->worker = worker_id;
    t->start = now_ns();
  } else t->end = now_ns();
}

static int compare_double(const void *a, const void *b);
static double sorted_median(const double *v, unsigned count);

static double us(uint64_t start, uint64_t end) { return (double)(end - start) / 1000; }

static void print_batch_profile(unsigned batch, unsigned first, unsigned last,
                                uint64_t published, uint64_t joined) {
  uint64_t starts[MAX_PARTICIPANTS] = {0}, last_end = 0;
  for (unsigned k = first; k <= last; ++k) {
    double durations[MAX_JOB_SLOTS];
    unsigned n = 0;
    for (unsigned j = 0; j < MAX_JOB_SLOTS; ++j) {
      const JobTime *t = &job_time[k][j];
      if (!t->end) continue;
      durations[n++] = us(t->start, t->end);
      if (t->end > last_end) last_end = t->end;
      uint64_t *start = &starts[t->worker];
      if (!*start || t->start < *start) *start = t->start;
    }
    qsort(durations, n, sizeof *durations, compare_double);
    const char *const names[] = {"fors", "xmss", "wots", "verify"};
    printf(" %s_job_us=%.3f", names[k], sorted_median(durations, n));
  }
  double latency[MAX_PARTICIPANTS];
  unsigned n = 0;
  for (unsigned w = 1; w < MAX_PARTICIPANTS; ++w)
    if (starts[w]) latency[n++] = us(published, starts[w]);
  qsort(latency, n, sizeof *latency, compare_double);
  printf(" workers%u=%u first_worker%u_us=%.3f median_worker%u_us=%.3f last_job_to_join%u_us=%.3f",
         batch, n, batch, n ? latency[0] : 0, batch, n ? sorted_median(latency, n) : 0,
         batch, us(last_end, joined));
}

static void print_profile(const Corpus *c, const Pair *p, unsigned r) {
  printf("# profile %s T=%u L=%u r=%u cache_build_ms=%.3f prepare_us=%.3f epoch_us=%.3f"
         " release_us=%.3f cleanup_us=%.3f", tags[c->set], p->threads, p->layers, r,
         p->layers ? us(stamp[SLH_CACHE_BEGIN], stamp[SLH_CACHE_END]) / 1000 : 0,
         us(stamp[SLH_PREPARE_BEGIN], stamp[SLH_TREES_BEGIN]),
         us(stamp[SLH_TREES_BEGIN], stamp[SLH_RELEASE_BEGIN]),
         us(stamp[SLH_RELEASE_BEGIN], stamp[SLH_RELEASE_END]),
         us(stamp[SLH_RELEASE_END], stamp[SLH_CLEANUP_END]));
  print_batch_profile(1, SLH_FORS, SLH_VERIFY, stamp[SLH_TREES_BEGIN], stamp[SLH_RELEASE_BEGIN]);
  putchar('\n');
}
#endif

/* A one-shot oracle, independent of all pool configurations, also supplies
 * expected bytes for the 18-thread Clever-only preflight. */
static void make_corpus(Corpus *c) {
  uint8_t seed[FASTSLHDSA_SEED_BYTES_MAX];
  for (size_t i = 0; i < sizeof seed; ++i) seed[i] = (uint8_t)(9 * i + 2);
  c->sk_len = fastslhdsa_secret_key_bytes(c->set);
  c->pk_len = fastslhdsa_public_key_bytes(c->set);
  c->sig_len = fastslhdsa_signature_bytes(c->set);
  c->refs = allocate(MESSAGES * c->sig_len);
  c->buf = allocate(c->sig_len);
  const Pair no_pool = {0};
  int st = fastslhdsa_keygen_from_seed(c->set, seed, fastslhdsa_seed_bytes(c->set),
                                       c->pk, c->pk_len, c->sk, c->sk_len);
  if (st) fail(c, &no_pool, "fastslhdsa keygen", st, 0);
  for (unsigned j = 0; j < MESSAGES; ++j) {
    for (unsigned b = 0; b < MSG_BYTES; ++b) c->msg[j][b] = (uint8_t)(j * 37 + b * 13 + 7);
    uint8_t *ref = c->refs + j * c->sig_len;
    size_t written = 0;
    st = fastslhdsa_sign_deterministic(c->set, c->sk, c->sk_len, c->msg[j], MSG_BYTES, NULL, 0,
                                       ref, c->sig_len, &written);
    if (st || written != c->sig_len) fail(c, &no_pool, "fastslhdsa reference sign/length", st, j);
    st = fastslhdsa_verify(c->set, c->pk, c->pk_len, c->msg[j], MSG_BYTES, NULL, 0, ref, c->sig_len);
    if (st) fail(c, &no_pool, "fastslhdsa reference verify", st, j);
  }
}

/* Length/status and byte comparison are outside the measured interval. */
static double sign_once(Corpus *c, const Pair *p, bool fast, unsigned j, bool preflight) {
  const uint8_t *ref = c->refs + j * c->sig_len;
  /* Even a partial write on the second implementation must be observable. */
  if (preflight)
    for (size_t i = 0; i < c->sig_len; ++i) c->buf[i] = (uint8_t)~ref[i];
  size_t written = 0;
  uint64_t start = now_ns();
  int st = fast ? fastslhdsa_signer_sign_deterministic(p->fast, c->msg[j], MSG_BYTES, NULL, 0,
                                                       c->buf, c->sig_len, &written)
                : clever_slhdsa_signer_sign(p->clever, c->msg[j], MSG_BYTES, NULL, 0, NULL, 0,
                                            c->buf, c->sig_len, &written);
  double ms = elapsed_ms(start);
  if (st || written != c->sig_len)
    fail(c, p, fast ? "fastslhdsa sign/length" : "Clever sign/length", st, j);
  if (memcmp(c->buf, ref, written))
    fail(c, p, fast ? "fastslhdsa signature mismatch" : "Clever signature mismatch", st, j);
  return ms;
}

static int compare_double(const void *a, const void *b) {
  double x = *(const double *)a, y = *(const double *)b;
  return (x > y) - (x < y);
}

static double sorted_median(const double *v, unsigned count) {
  return (v[(count - 1) / 2] + v[count / 2]) * 0.5;
}

static void print_times(size_t bytes, double init, double first, double *times, unsigned rounds) {
  qsort(times, rounds, sizeof *times, compare_double);
  unsigned p95 = (95 * rounds + 99) / 100 - 1;
  printf(" %zu %.3f %.3f %.3f %.3f %.3f", bytes, init, first, sorted_median(times, rounds),
         times[0], times[p95]);
}

/* Percentile bootstrap over matched rounds, with a reproducible PRNG. */
static void print_ratio(double *ratios, unsigned rounds) {
  qsort(ratios, rounds, sizeof *ratios, compare_double);
  printf(" %.3f", sorted_median(ratios, rounds));
  if (rounds < 20) { printf(" - -"); return; }
  double medians[BOOTSTRAPS], sample[MAX_ROUNDS];
  uint32_t rng = 0x73d1ac4bu;
  for (unsigned i = 0; i < BOOTSTRAPS; ++i) {
    for (unsigned j = 0; j < rounds; ++j) {
      rng ^= rng << 13;
      rng ^= rng >> 17;
      rng ^= rng << 5;
      sample[j] = ratios[((uint64_t)rng * rounds) >> 32];
    }
    qsort(sample, rounds, sizeof *sample, compare_double);
    medians[i] = sorted_median(sample, rounds);
  }
  qsort(medians, BOOTSTRAPS, sizeof *medians, compare_double);
  printf(" %.3f %.3f", medians[BOOTSTRAPS / 40 - 1], medians[BOOTSTRAPS - BOOTSTRAPS / 40 - 1]);
}

static void bench_pair(Corpus *c, unsigned threads, unsigned layers, unsigned rounds) {
  Pair p = {.threads = threads, .layers = layers};
  bool paired = threads <= FASTSLHDSA_THREADS_MAX;
  size_t cb = clever_slhdsa_signer_bytes(c->set, (uint8_t)layers), fb = 0;
  double init[2] = {0}, first[2] = {0};
#ifdef CLEVER_SLHDSA_BENCH_PROFILE
  atomic_store(&workers, 0);
  memset(job_time, 0, sizeof job_time);
#endif
  uint64_t start = now_ns();
  int st = clever_slhdsa_signer_new(&p.clever, c->set, c->sk, c->sk_len, threads, layers);
  init[0] = elapsed_ms(start);
  if (st) fail(c, &p, "Clever init", st, 0);
  if (paired) {
    fb = fastslhdsa_signer_size(c->set, (int32_t)layers);
    start = now_ns();
    p.fast = allocate(fb);
    st = fastslhdsa_signer_init(p.fast, fb, c->set, c->sk, c->sk_len, threads, (int32_t)layers);
    init[1] = elapsed_ms(start);
    if (st) fail(c, &p, "fastslhdsa init", st, 0);
  }
  for (unsigned j = 0; j < MESSAGES; ++j) {
    double ms = sign_once(c, &p, false, j, true);
    if (j == 0) first[0] = ms;
    if (paired) {
      ms = sign_once(c, &p, true, j, true);
      if (j == 0) first[1] = ms;
    }
  }


  /* Alternate AB/BA. Rotate the corpus after each pass so that a message
   * appears in both orderings. Both sides sign the same message each round. */
  double times[2][MAX_ROUNDS], ratios[MAX_ROUNDS];
  for (unsigned r = 0; r < rounds; ++r) {
    unsigned j = (r + r / MESSAGES) % MESSAGES;
    for (unsigned step = 0; step < (paired ? 2u : 1u); ++step) {
      unsigned impl = paired ? (step ^ (r & 1u)) : 0;
      times[impl][r] = sign_once(c, &p, impl == 1, j, false);
    }
#ifdef CLEVER_SLHDSA_BENCH_PROFILE
    print_profile(c, &p, r);
#endif
    if (paired) ratios[r] = times[1][r] / times[0][r];
  }
  clever_slhdsa_signer_free(p.clever);
  if (paired) {
    st = fastslhdsa_signer_destroy(p.fast);
    if (st) fail(c, &p, "fastslhdsa destroy", st, 0);
    free(p.fast);
  }
  printf("%s %u %u", tags[c->set], threads, layers);
  print_times(cb, init[0], first[0], times[0], rounds);
  if (paired) {
    print_times(fb, init[1], first[1], times[1], rounds);
    print_ratio(ratios, rounds);
  } else printf(" - - - - - - - - -");
  putchar('\n');
  fflush(stdout);
}

static void usage(const char *prog) {
  fprintf(stderr, "usage: %s [--set sha2_128s | --all] [--rounds 1..101] "
                  "[--threads 1|4|8|16|18 | --include-18] [--layers 0|1|2]\n", prog);
  exit(2);
}

static unsigned number(const char *arg, unsigned min, unsigned max, const char *prog) {
  char *end;
  unsigned long n = strtoul(arg, &end, 10);
  if (*arg < '0' || *arg > '9' || *end || n < min || n > max) usage(prog);
  return (unsigned)n;
}

int main(int argc, char **argv) {
  if (fastslhdsa_check_abi(FASTSLHDSA_ABI_VERSION)) {
    fprintf(stderr, "fastslhdsa ABI mismatch\n");
    return EXIT_FAILURE;
  }
  bool selected[13] = {0}, explicit_sets = false, include18 = false;
  unsigned rounds = 20, only_t = 0, only_l = 3;
  const unsigned threads[] = {1, 4, 8, 16, 18};
  for (int i = 1; i < argc; ++i) {
    if (!strcmp(argv[i], "--set") && i + 1 < argc) {
      const char *tag = argv[++i];
      unsigned s = 1;
      while (s <= 12 && strcasecmp(tag, tags[s]) && strcasecmp(tag, fastslhdsa_param_name((int32_t)s))) ++s;
      if (s == 13) usage(argv[0]);
      selected[s] = explicit_sets = true;
    } else if (!strcmp(argv[i], "--all")) {
      for (unsigned s = 1; s <= 12; ++s) selected[s] = true;
      explicit_sets = true;
    } else if (!strcmp(argv[i], "--rounds") && i + 1 < argc) {
      rounds = number(argv[++i], 1, MAX_ROUNDS, argv[0]);
    } else if (!strcmp(argv[i], "--threads") && i + 1 < argc) {
      only_t = number(argv[++i], 1, 18, argv[0]);
      if (only_t != 1 && only_t != 4 && only_t != 8 && only_t != 16 && only_t != 18) usage(argv[0]);
    } else if (!strcmp(argv[i], "--layers") && i + 1 < argc) {
      only_l = number(argv[++i], 0, 2, argv[0]);
    } else if (!strcmp(argv[i], "--include-18")) include18 = true;
    else usage(argv[0]);
  }
  if (!explicit_sets) {
    const uint8_t showcase[] = {1, 2, 5, 7, 9, 11};
    for (size_t i = 0; i < sizeof showcase; ++i) selected[showcase[i]] = true;
  }
  printf("# fastslhdsa %s (%s), %u paired rounds, %u distinct verified messages. All times in ms.\n"
         "# init includes allocation, pool startup, key validation and cache build. Bytes exclude OS thread stacks.\n"
         "# first is the first preflight sign; warm timings follow the full byte-for-byte preflight.\n"
         "# ratio is median(paired fast/Clever); CI is the paired percentile bootstrap 95%% interval (>=20 rounds).\n"
         "set T L clever_bytes clever_init_ms clever_first_ms clever_median_ms clever_min_ms clever_p95_ms "
         "fast_bytes fast_init_ms fast_first_ms fast_median_ms fast_min_ms fast_p95_ms ratio ci_low ci_high\n",
         fastslhdsa_version(), fastslhdsa_cpu_variant(), rounds, MESSAGES);
  fflush(stdout);
  for (uint8_t set = 1; set <= 12; ++set) {
    if (!selected[set]) continue;
    Corpus c = {.set = set};
    make_corpus(&c);
    for (size_t i = 0; i < sizeof threads / sizeof threads[0]; ++i) {
      unsigned t = threads[i];
      if (only_t ? t != only_t : (t == 18 && !include18)) continue;
      for (unsigned layers = 0; layers <= 2; ++layers)
        if (only_l == 3 || layers == only_l) bench_pair(&c, t, layers, rounds);
    }
    free(c.buf);
    free(c.refs);
  }
  return 0;
}
