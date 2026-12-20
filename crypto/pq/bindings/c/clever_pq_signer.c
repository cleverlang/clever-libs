#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#if defined(__APPLE__) && !defined(_DARWIN_C_SOURCE)
#define _DARWIN_C_SOURCE
#endif
#include "clever_pq_signer.h"
#include "clever_pq_signer_jobs.h"
#ifndef CLEVER_PQ_HEADER
#define CLEVER_PQ_HEADER "clever_pq.h"
#endif
#include CLEVER_PQ_HEADER

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <time.h>
#ifdef __APPLE__
#include <pthread/qos.h>
#if defined(__aarch64__) && defined(__ARM_FEATURE_SHA2)
#include <arm_neon.h>
#include <sys/sysctl.h>
#endif
/* A macOS 14.4+ deployment target has public compare-and-wait. Older
 * targets and other pthread systems use the same predicate with a condvar. */
#if defined(__ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__) && \
    __ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__ >= 140400 && \
    !defined(CLEVER_SLHDSA_PTHREAD_WAIT) && __has_include(<os/os_sync_wait_on_address.h>)
#include <os/os_sync_wait_on_address.h>
#define SLH_ADDRESS_WAIT 1
#endif
#endif
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

enum { MAX_THREADS = 18, MAX_N = 32, MAX_LAYERS = 22, MAX_FORS = 35, PLAN_BYTES = 96, DIGEST_BYTES = 64 };
#if defined(__APPLE__) && defined(__aarch64__)
enum { CACHE_LINE = 128 };
#else
enum { CACHE_LINE = 64 };
#endif

enum Batch { CACHE_TREES, CACHE_LINKS, SIGN_TREES, SIGN_WOTS, SIGN_VERIFY };

typedef struct {
  unsigned n, d, h, a, k;
  SlhKeygen *keygen;
} Shape;

#define SHAPES(family) \
  {16, 7, 9, 12, 14, pq_slhdsa_##family##_128s_keygen_internal}, \
  {16, 22, 3, 6, 33, pq_slhdsa_##family##_128f_keygen_internal}, \
  {24, 7, 9, 14, 17, pq_slhdsa_##family##_192s_keygen_internal}, \
  {24, 22, 3, 8, 33, pq_slhdsa_##family##_192f_keygen_internal}, \
  {32, 8, 8, 14, 22, pq_slhdsa_##family##_256s_keygen_internal}, \
  {32, 17, 4, 9, 35, pq_slhdsa_##family##_256f_keygen_internal}
static const Shape shapes[] = {SHAPES(sha2), SHAPES(shake)};
#undef SHAPES

typedef struct {
  const Shape *shape;
  unsigned fh, xh, fparts, xparts, fors_jobs, xmss_jobs, wots_jobs, leaves, trees;
  size_t fors_bytes, xmss_bytes, inputs_bytes;
  size_t tree_bytes, cache_bytes, wots_bytes, layer_bytes, ht_offset, sig_bytes;
  size_t work_bytes, total;
} Layout;

struct Signer {
  Layout l;
  uint8_t set, layers, sk[4 * MAX_N], deterministic_rand[MAX_N];
  uint8_t *cache, *plan, *fors, *xmss, *inputs, *stage, *digest, *diffs;
  pthread_mutex_t request, pool;
  pthread_cond_t work, done;
  pthread_t workers[MAX_THREADS - 1];
  unsigned started;
  _Alignas(CACHE_LINE) atomic_uint generation; /* zero stops the pool */
  _Alignas(CACHE_LINE) atomic_uint sleepers;
  _Alignas(CACHE_LINE) atomic_uint available;
  _Alignas(CACHE_LINE) atomic_uint unfinished;
  _Alignas(CACHE_LINE) atomic_bool caller_waiting;
  _Alignas(CACHE_LINE) atomic_bool failed;
  _Alignas(CACHE_LINE) enum Batch batch;
  atomic_uint fors_parts[MAX_FORS], parts[MAX_LAYERS + 1], verify_deps[MAX_LAYERS];
  _Alignas(CACHE_LINE) _Atomic uint64_t ready;
  _Alignas(CACHE_LINE) uint8_t data[]; /* aligned private workspace, then aligned persistent cache */
};

static const uint8_t empty_input;

#if defined(__APPLE__)
/* Darwin exposes Annex K when requested before the first libc header. */
extern int memset_s(void *, size_t, int, size_t);
#endif

static void wipe(void *ptr, size_t bytes) {
#if defined(__APPLE__)
  (void)memset_s(ptr, bytes, 0, bytes);
#else
  /* An observable indirect call retains the wipe even on dead storage,
   * while libc can clear cache-sized regions with wide stores. */
  static void *(*const volatile clear)(void *, int, size_t) = memset;
  clear(ptr, 0, bytes);
#endif
}

static bool equal_bytes(const uint8_t *a, const uint8_t *b, size_t n) {
  unsigned diff = 0;
  for (size_t i = 0; i < n; ++i) diff |= a[i] ^ b[i];
  return diff == 0;
}

static bool layout(uint8_t set, unsigned layers, Layout *l) {
  if (set == 0 || set > sizeof shapes / sizeof shapes[0] || layers > 2) return false;
  const Shape *p = &shapes[set - 1];
  const unsigned bf = p->a < 10 ? p->a : 10;
  unsigned bx = p->h < 5 ? p->h : 5;
#ifndef CLEVER_SLHDSA_COARSE_XMSS
  if (set <= 6 && p->h <= 4) bx = 2;
#endif
  if (set == 11) bx = 4; /* 16-leaf tiles on SHAKE-256s */
  l->fh = bf;
  l->xh = bx;
  const size_t n = p->n;
  l->shape = p;
  l->fparts = 1u << (p->a - bf);
  l->xparts = 1u << (p->h - bx);
  l->fors_jobs = p->k * l->fparts;
  l->xmss_jobs = (p->d - layers) * l->xparts;
  l->wots_jobs = p->d - (layers == 2);
  l->leaves = 1u << p->h;
  l->trees = layers == 2 ? 1 + l->leaves : layers;
  l->fors_bytes = 2 * n * l->fors_jobs;
  l->xmss_bytes = 2 * n * l->xmss_jobs;
  l->inputs_bytes = p->d * n;
  l->tree_bytes = (2 * l->leaves - 1) * n;
  l->wots_bytes = (2 * n + 3) * n;
  l->cache_bytes = layers ? 2 * n + l->trees * l->tree_bytes : 0;
  if (layers == 2) l->cache_bytes += l->leaves * l->wots_bytes;
  l->ht_offset = n + p->k * (1 + p->a) * n;
  l->layer_bytes = l->wots_bytes + p->h * n;
  l->sig_bytes = l->ht_offset + p->d * l->layer_bytes;
  l->work_bytes = PLAN_BYTES + l->fors_bytes + l->xmss_bytes + l->inputs_bytes + l->sig_bytes
                  + n + DIGEST_BYTES + p->d + 1;
  /* Only trusted shapes enter these products: <=513 trees of <=32736 bytes,
   * 512 links of <=2144 bytes, and two n-byte roots per tree tile. */
  _Static_assert(SIZE_MAX >= UINT32_MAX, "SLH-DSA requires at least 32-bit size_t");
  if (sizeof(Signer) > SIZE_MAX - (l->cache_bytes + l->work_bytes)) return false;
  l->total = sizeof(Signer) + l->cache_bytes +
             (l->work_bytes + CACHE_LINE - 1) / CACHE_LINE * CACHE_LINE;
  if (l->total > SIZE_MAX - (CACHE_LINE - 1)) return false;
  l->total = (l->total + CACHE_LINE - 1) / CACHE_LINE * CACHE_LINE;
  return true;
}

size_t clever_slhdsa_signer_bytes(uint8_t set, uint8_t cached_layers) {
  Layout l;
  return layout(set, cached_layers, &l) ? l.total : 0;
}

static _Thread_local bool prefer_x4;

static bool run_job(Signer *s, enum Batch batch, unsigned id) {
  const Layout *l = &s->l;
  const size_t n = l->shape->n;
  if (batch == CACHE_TREES || batch == CACHE_LINKS) {
    uint8_t *trees = s->cache + 2 * n;
    if (batch == CACHE_TREES)
      return slhdsa_cache_build_job(s->set, s->layers, 0, s->sk, 4 * n, id, &empty_input, 0,
                                    trees + id * l->tree_bytes, l->tree_bytes);
    uint8_t nodes[2 * MAX_N];
    memcpy(nodes, trees + (1 + id) * l->tree_bytes, n);
    memcpy(nodes + n, trees + (l->leaves - 1 + id) * n, n);
    uint8_t *links = trees + l->trees * l->tree_bytes;
    bool ok = slhdsa_cache_build_job(s->set, s->layers, 1, s->sk, 4 * n, id, nodes, 2 * n,
                                     links + id * l->wots_bytes, l->wots_bytes);
    wipe(nodes, sizeof nodes);
    return ok;
  }
  if (batch == SIGN_WOTS)
    return slhdsa_xmss_job(s->set, 1, s->sk, 4 * n, s->plan, PLAN_BYTES, id, 0,
                           s->inputs + id * n, n, s->stage + l->ht_offset + id * l->layer_bytes,
                           l->wots_bytes);
  if (batch == SIGN_VERIFY)
    return slhdsa_verify_slot(s->set, id, s->sk, 4 * n, s->digest,
                             s->stage, l->sig_bytes, s->inputs, l->inputs_bytes, s->diffs + id);
  const bool twin = (id & 1) != 0;
  id /= 2;
  const bool fors = id < l->fors_jobs;
  if (!fors) id -= l->fors_jobs;
  unsigned parts = fors ? l->fparts : l->xparts;
  unsigned index = id / parts;
  uint8_t *root = (fors ? s->fors : s->xmss) + (2 * id + twin) * n;
  unsigned height = fors ? l->fh : l->xh;
  uint8_t *path = fors ? s->stage + n + index * (1 + l->shape->a) * n
                       : s->stage + l->ht_offset + index * l->layer_bytes + l->wots_bytes;
  return slhdsa_packed_tree(s->set, fors, height, index, id % parts, twin, prefer_x4,
                            s->sk, 4 * n, s->plan, PLAN_BYTES, root, n, path, (height + fors) * n);
}

#ifdef CLEVER_SLHDSA_BENCH_PROFILE
static bool profiled_job(Signer *s, enum Batch batch, unsigned id) {
  if (batch != SIGN_TREES && batch != SIGN_WOTS && batch != SIGN_VERIFY)
    return run_job(s, batch, id);
  enum SlhBenchJob kind = batch == SIGN_WOTS ? SLH_WOTS :
                          batch == SIGN_VERIFY ? SLH_VERIFY :
                          id < 2 * s->l.fors_jobs ? SLH_FORS : SLH_XMSS;
  unsigned slot = kind == SLH_XMSS ? id - 2 * s->l.fors_jobs : id;
  slh_bench_job(kind, slot, true);
  bool ok = run_job(s, batch, id);
  slh_bench_job(kind, slot, false);
  return ok;
}
#else
#define profiled_job run_job
#endif

/* Ready bits 0..d-1 sign WOTS, bits 24..24+d verify. Initial tree
 * tickets pin all successor work. Every publisher drains ready work before
 * returning its final ticket. A tardy worker can miss the whole epoch. */
enum { VERIFY_BIT = 24 };

static void publish(Signer *s, unsigned bit) {
  atomic_fetch_or_explicit(&s->ready, UINT64_C(1) << bit, memory_order_release);
}

static void verify_dependency(Signer *s, unsigned layer) {
  if (atomic_fetch_sub_explicit(&s->verify_deps[layer], 1, memory_order_acq_rel) == 1)
    publish(s, VERIFY_BIT + layer + 1);
}

static bool reduce_slot(Signer *s, unsigned slot) {
  const Layout *l = &s->l;
  const size_t n = l->shape->n;
  const unsigned fresh = l->shape->d - s->layers;
  const uint8_t *rows = s->fors;
  size_t bytes = l->fors_bytes;
  if (slot) {
    bytes = slot <= fresh ? 2 * n * l->xparts : 0;
    rows = bytes ? s->xmss + (slot - 1) * bytes : &empty_input;
  }
  if (!slhdsa_reduce_slot(s->set, slot, l->xh, s->sk, 4 * n, s->plan, PLAN_BYTES,
                          rows, bytes, s->cache, l->cache_bytes, s->inputs + slot * n, n,
                          s->stage, l->sig_bytes)) return false;
  if (!slot) publish(s, VERIFY_BIT);
  else verify_dependency(s, slot - 1); /* own path and expected root */
  if (slot < l->wots_jobs) publish(s, slot);
  else if (slot < l->shape->d) verify_dependency(s, slot); /* input for cached WOTS */
  return true;
}

static bool drain_ready(Signer *s) {
  uint64_t bits = atomic_load_explicit(&s->ready, memory_order_relaxed);
  while (bits && !atomic_load_explicit(&s->failed, memory_order_relaxed)) {
    unsigned bit = (unsigned)__builtin_ctzll(bits);
    uint64_t mask = UINT64_C(1) << bit;
    if (!atomic_compare_exchange_weak_explicit(&s->ready, &bits, bits ^ mask,
                                               memory_order_acquire, memory_order_relaxed))
      continue;
    if (bit >= VERIFY_BIT) {
      if (!profiled_job(s, SIGN_VERIFY, bit - VERIFY_BIT)) return false;
    } else {
      if (!profiled_job(s, SIGN_WOTS, bit)) return false;
      verify_dependency(s, bit);
    }
    bits = atomic_load_explicit(&s->ready, memory_order_relaxed);
  }
  return true;
}

static bool finish_fors_tree(Signer *s, unsigned tree) {
  const Layout *l = &s->l;
  const size_t n = l->shape->n, bytes = 2 * n * l->fparts;
  uint8_t *rows = s->fors + tree * bytes;
  if (l->fparts > 1) {
    uint8_t pair[2 * MAX_N];
    uint8_t *path = s->stage + (2 + tree * (1 + l->shape->a)) * n;
    bool ok = slhdsa_reduce_fors_tree(s->set, tree, s->sk, 4 * n, s->plan, PLAN_BYTES,
                                      rows, bytes, pair, 2 * n, path, l->shape->a * n);
    if (ok) memcpy(rows, pair, 2 * n);
    wipe(pair, sizeof pair);
    if (!ok) return false;
  }
  return equal_bytes(rows, rows + n, n);
}

static bool tree_ticket(Signer *s, unsigned id) {
  const Layout *l = &s->l;
  /* Start FORS early on short trees. On tall trees start the longer XMSS
   * tiles first so FORS jobs can fill gaps near the end of the epoch. */
  if (l->shape->h <= 4)
    id = 2 * (l->fors_jobs + l->xmss_jobs) - 1 - id;
  if (!profiled_job(s, SIGN_TREES, id)) return false;
  unsigned piece = id / 2;
  unsigned slot = piece < l->fors_jobs ? 0 : 1 + (piece - l->fors_jobs) / l->xparts;
  if (!slot) {
    unsigned tree = piece / l->fparts;
    if (atomic_fetch_sub_explicit(&s->fors_parts[tree], 1, memory_order_acq_rel) != 1)
      return drain_ready(s);
    if (!finish_fors_tree(s, tree)) return false;
  }
  if (atomic_fetch_sub_explicit(&s->parts[slot], 1, memory_order_acq_rel) == 1 &&
      !reduce_slot(s, slot)) return false;
  return drain_ready(s);
}

/* Poll only across a possible handoff. Idle workers park indefinitely.
 * Group hints to avoid reading the system clock for every atomic load. */
#ifndef CLEVER_SLHDSA_SPIN_US
#define CLEVER_SLHDSA_SPIN_US 100
#endif
static uint64_t monotonic_ns(void) {
  struct timespec t;
  if (clock_gettime(CLOCK_MONOTONIC, &t)) return 0;
  return (uint64_t)t.tv_sec * UINT64_C(1000000000) + (uint64_t)t.tv_nsec;
}

/* On M5 Max the measured integer/SHA throughput ratio is about 0.165
 * on Super and 0.26 on Performance cores. Migration can stale the hint. */
#if defined(__APPLE__) && defined(__aarch64__) && defined(__ARM_FEATURE_SHA2)
static pthread_once_t cpu_once = PTHREAD_ONCE_INIT;
static bool m5_max;
static void detect_m5_max(void) {
  char brand[128] = {0};
  size_t size = sizeof brand;
  m5_max = sysctlbyname("machdep.cpu.brand_string", brand, &size, NULL, 0) == 0
        && strcmp(brand, "Apple M5 Max") == 0;
}

static bool core_prefers_x4(void) {
  uint32x4_t a[8], b[8];
  for (unsigned i = 0; i < 8; ++i) {
    a[i] = vdupq_n_u32(1 + i);
    b[i] = vdupq_n_u32(17 + i);
  }
  uint64_t start = monotonic_ns();
  for (unsigned i = 0; i < 160; ++i) {
    for (unsigned j = 0; j < 8; ++j) {
      uint32x4_t old = a[j];
      a[j] = vsha256hq_u32(old, b[j], b[j]);
      b[j] = vsha256h2q_u32(b[j], old, old);
    }
  }
  __asm__ volatile("" :: "m"(a), "m"(b) : "memory");
  uint64_t middle = monotonic_ns();
  uint64_t x0 = middle, x1 = middle + 1, x2 = middle + 2, x3 = middle + 3;
  uint64_t x4 = middle + 4, x5 = middle + 5, x6 = middle + 6, x7 = middle + 7;
  uint64_t x8 = middle + 8, x9 = middle + 9, x10 = middle + 10, x11 = middle + 11;
#define PROBE_STEP(x) do {                        \
    (x) ^= UINT64_C(0x9e3779b97f4a7c15);           \
    (x) = ((x) >> 13) | ((x) << 51);              \
    __asm__ volatile("" : "+r"(x));                \
  } while (0)
  for (unsigned i = 0; i < 320; ++i) {
    PROBE_STEP(x0); PROBE_STEP(x1); PROBE_STEP(x2); PROBE_STEP(x3);
    PROBE_STEP(x4); PROBE_STEP(x5); PROBE_STEP(x6); PROBE_STEP(x7);
    PROBE_STEP(x8); PROBE_STEP(x9); PROBE_STEP(x10); PROBE_STEP(x11);
  }
#undef PROBE_STEP
  uint64_t end = monotonic_ns();
  return middle > start && end > middle &&
         (double)(end - middle) * (160 * 16) > 0.21 * (middle - start) * (320 * 12);
}
#endif

static void select_leaf_kernel(const Signer *s) {
#if defined(__APPLE__) && defined(__aarch64__) && defined(__ARM_FEATURE_SHA2)
  static _Thread_local bool measured;
  if (!measured && s->set >= 7 && s->l.xh >= 4) {
    pthread_once(&cpu_once, detect_m5_max);
    prefer_x4 = m5_max && core_prefers_x4();
    measured = true;
  }
#else
  (void)s;
#endif
}

static void spin_until(const atomic_uint *word, unsigned value, bool equal) {
  if (!CLEVER_SLHDSA_SPIN_US ||
      (atomic_load_explicit(word, memory_order_acquire) == value) == equal) return;
  uint64_t start = monotonic_ns();
  if (!start) return;
  do {
    for (unsigned i = 0; i < 16; ++i) {
      if ((atomic_load_explicit(word, memory_order_acquire) == value) == equal) return;
#if defined(__aarch64__) && defined(__clang__)
      __builtin_arm_yield();
#elif (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
      __builtin_ia32_pause();
#else
      sched_yield();
#endif
    }
  } while (monotonic_ns() - start < UINT64_C(1000) * CLEVER_SLHDSA_SPIN_US);
}

/* Claim before touching the descriptor. Even a delayed CAS that finds the
 * same ticket count in a later batch acquires that batch's publication.
 * Each owned ticket pins the descriptor and its rows until completion. */
static bool claim_jobs(Signer *s) {
  unsigned left = atomic_load_explicit(&s->available, memory_order_relaxed);
  unsigned completed = 0;
  bool signing = false;
  while (left) {
    if (!atomic_compare_exchange_weak_explicit(&s->available, &left, left - 1,
                                               memory_order_acquire, memory_order_relaxed))
      continue;
    signing = s->batch == SIGN_TREES;
    ++completed;
    if (!(signing ? tree_ticket(s, left - 1) : profiled_job(s, s->batch, left - 1))) {
      atomic_store_explicit(&s->failed, true, memory_order_relaxed);
      completed += atomic_exchange_explicit(&s->available, 0, memory_order_relaxed);
      break;
    }
    left = atomic_load_explicit(&s->available, memory_order_relaxed);
  }
  /* The last decrement joins all prior participants' writes. The SC
   * decrement and waiter registration also prevent a missed done signal. */
  if (completed && atomic_fetch_sub(&s->unfinished, completed) == completed &&
      atomic_load(&s->caller_waiting)) {
    pthread_mutex_lock(&s->pool);
    pthread_cond_signal(&s->done);
    pthread_mutex_unlock(&s->pool);
  }
  return signing;
}

static void *worker(void *arg) {
  Signer *s = arg;
#if defined(__APPLE__) && defined(CLEVER_SLHDSA_INTERACTIVE_QOS)
  (void)pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
#endif
#ifdef CLEVER_SLHDSA_BENCH_PROFILE
  slh_bench_worker();
#endif
  select_leaf_kernel(s);
  unsigned seen = 1;
  for (;;) {
    unsigned gen = atomic_load_explicit(&s->generation, memory_order_acquire);
    if (gen == seen) {
#ifdef SLH_ADDRESS_WAIT
      atomic_fetch_add(&s->sleepers, 1);
      while ((gen = atomic_load(&s->generation)) == seen)
        os_sync_wait_on_address(&s->generation, seen, sizeof s->generation, OS_SYNC_WAIT_ON_ADDRESS_NONE);
      atomic_fetch_sub_explicit(&s->sleepers, 1, memory_order_relaxed);
#else
      pthread_mutex_lock(&s->pool);
      atomic_fetch_add(&s->sleepers, 1);
      while ((gen = atomic_load(&s->generation)) == seen)
        pthread_cond_wait(&s->work, &s->pool);
      atomic_fetch_sub_explicit(&s->sleepers, 1, memory_order_relaxed);
      pthread_mutex_unlock(&s->pool);
#endif
    }
    if (!gen) return NULL;
    seen = gen;
    if (claim_jobs(s)) spin_until(&s->generation, seen, false);
  }
}

static void wake_workers(Signer *s) {
#ifdef SLH_ADDRESS_WAIT
  os_sync_wake_by_address_all(&s->generation, sizeof s->generation, OS_SYNC_WAKE_BY_ADDRESS_NONE);
#else
  pthread_mutex_lock(&s->pool);
  pthread_cond_broadcast(&s->work);
  pthread_mutex_unlock(&s->pool);
#endif
}

static bool dispatch(Signer *s, enum Batch batch, unsigned jobs) {
  if (!s->started || jobs == 1) {
    atomic_store_explicit(&s->failed, false, memory_order_relaxed);
    for (unsigned i = jobs; i; --i)
      if (!(batch == SIGN_TREES ? tree_ticket(s, i - 1) : profiled_job(s, batch, i - 1))) return false;
    return true;
  }

  s->batch = batch;
  atomic_store_explicit(&s->failed, false, memory_order_relaxed);
  atomic_store_explicit(&s->unfinished, jobs, memory_order_relaxed);
  unsigned gen = atomic_load_explicit(&s->generation, memory_order_relaxed) + 1;
  atomic_store_explicit(&s->available, jobs, memory_order_release);
  atomic_store(&s->generation, gen ? gen : 1);
  /* SC generation and registration: either a sleeper observes the new
   * generation before parking or the publisher observes its registration. */
  if (atomic_load(&s->sleepers)) wake_workers(s);
  claim_jobs(s);
  spin_until(&s->unfinished, 0, true);
  if (atomic_load_explicit(&s->unfinished, memory_order_acquire)) {
    pthread_mutex_lock(&s->pool);
    atomic_store(&s->caller_waiting, true);
    while (atomic_load(&s->unfinished)) pthread_cond_wait(&s->done, &s->pool);
    atomic_store_explicit(&s->caller_waiting, false, memory_order_relaxed);
    pthread_mutex_unlock(&s->pool);
  }
  return !atomic_load_explicit(&s->failed, memory_order_relaxed);
}

static bool build_cache(Signer *s) {
  const size_t n = s->l.shape->n;
  if (s->layers == 0) {
    uint8_t pk[2 * MAX_N], sk[4 * MAX_N];
    s->l.shape->keygen(pk, sk, s->sk, s->sk + n, s->sk + 2 * n);
    bool ok = equal_bytes(pk, s->sk + 2 * n, 2 * n);
    wipe(sk, sizeof sk);
    wipe(pk, sizeof pk);
    return ok;
  }
  memcpy(s->cache, s->sk + 2 * n, 2 * n);
  if (!dispatch(s, CACHE_TREES, s->l.trees)) return false;
  if (!equal_bytes(s->cache + 2 * n, s->sk + 3 * n, n)) return false;
  return s->layers == 1 || dispatch(s, CACHE_LINKS, s->l.leaves);
}

/* The caller owns the stated live objects. Check NULL, address wrap and
 * overlap without adding a length to a potentially untrusted pointer. */
static bool valid_span(const void *p, size_t len) {
  return len == 0 || (p && len - 1 <= UINTPTR_MAX - (uintptr_t)p);
}

static bool overlaps(const void *a, size_t an, const void *b, size_t bn) {
  uintptr_t x = (uintptr_t)a, y = (uintptr_t)b;
  return an && bn && (x <= y ? y - x < an : x - y < bn);
}

int clever_slhdsa_signer_new(Signer **out, uint8_t set, const uint8_t *sk, size_t sk_len,
                             unsigned threads, unsigned layers) {
  Layout l;
  if (!valid_span(out, sizeof *out) || (uintptr_t)out % _Alignof(Signer *) ||
      overlaps(out, sizeof *out, sk, sk_len)) return CLEVER_SLHDSA_BAD_ARGUMENT;
  *out = NULL;
  if (!layout(set, layers, &l) || threads < 1 || threads > MAX_THREADS ||
      sk_len != 4 * l.shape->n || !valid_span(sk, sk_len)) return CLEVER_SLHDSA_BAD_ARGUMENT;
  Signer *s = aligned_alloc(CACHE_LINE, l.total);
  if (!s) return CLEVER_SLHDSA_NO_MEMORY;
  memset(s, 0, l.total);
  s->l = l;
  s->set = set;
  s->layers = (uint8_t)layers;
  s->plan = s->data;
  s->cache = s->plan + ((l.work_bytes + CACHE_LINE - 1) / CACHE_LINE * CACHE_LINE);
  s->fors = s->plan + PLAN_BYTES;
  s->xmss = s->fors + l.fors_bytes;
  s->inputs = s->xmss + l.xmss_bytes;
  s->stage = s->inputs + l.inputs_bytes + l.shape->n;
  s->digest = s->stage + l.sig_bytes;
  s->diffs = s->digest + DIGEST_BYTES;
  memcpy(s->sk, sk, sk_len);
  atomic_init(&s->generation, 1);
  atomic_init(&s->available, 0);
  atomic_init(&s->unfinished, 0);
  atomic_init(&s->sleepers, 0);
  atomic_init(&s->caller_waiting, false);
  atomic_init(&s->failed, false);
  atomic_init(&s->ready, 0);
  for (unsigned i = 0; i < l.shape->k; ++i) atomic_init(&s->fors_parts[i], 0);
  for (unsigned i = 0; i <= l.shape->d; ++i) atomic_init(&s->parts[i], 0);
  for (unsigned i = 0; i < l.shape->d; ++i) atomic_init(&s->verify_deps[i], 0);

  if (pthread_mutex_init(&s->request, NULL)) goto fail_alloc;
  if (pthread_mutex_init(&s->pool, NULL)) goto fail_request;
  if (pthread_cond_init(&s->work, NULL)) goto fail_pool;
  if (pthread_cond_init(&s->done, NULL)) goto fail_work;
  while (s->started < threads - 1) {
    if (pthread_create(&s->workers[s->started], NULL, worker, s)) {
      clever_slhdsa_signer_free(s);
      return CLEVER_SLHDSA_THREAD_ERROR;
    }
    ++s->started;
  }
  SLH_MARK(SLH_CACHE_BEGIN);
  bool key_ok = build_cache(s);
  SLH_MARK(SLH_CACHE_END);
  if (!key_ok) {
    clever_slhdsa_signer_free(s);
    return CLEVER_SLHDSA_FAULT;
  }
  *out = s;
  return CLEVER_SLHDSA_OK;

fail_work:
  pthread_cond_destroy(&s->work);
fail_pool:
  pthread_mutex_destroy(&s->pool);
fail_request:
  pthread_mutex_destroy(&s->request);
fail_alloc:
  wipe(s, l.total);
  free(s);
  return CLEVER_SLHDSA_THREAD_ERROR;
}

static bool sign_request(Signer *s, const uint8_t *msg, size_t msg_len, const uint8_t *ctx,
                         size_t ctx_len, const uint8_t *addrnd, uint8_t *sig) {
  const Layout *l = &s->l;
  const size_t n = l->shape->n;
  bool hedged = addrnd != NULL;
  if (!addrnd) addrnd = s->deterministic_rand;
  const uint8_t *cache = s->layers ? s->cache : &empty_input;
  if (s->layers && !equal_bytes(cache, s->sk + 2 * n, 2 * n)) return false;
  if (!slhdsa_prepare(s->set, s->layers, hedged, s->sk, 4 * n, msg, msg_len, ctx, ctx_len,
                      addrnd, n, s->plan, PLAN_BYTES)) return false;

  select_leaf_kernel(s);
  const unsigned d = l->shape->d, fresh = d - s->layers;
  memcpy(s->stage, s->plan + 4, n);
  if (s->plan[2] != s->layers ||
      !slhdsa_verify_prepare(s->set, hedged, s->sk, 4 * n, msg, msg_len, ctx, ctx_len,
                             addrnd, n, s->plan, PLAN_BYTES, s->stage, l->sig_bytes, s->digest))
    return false;
  memset(s->diffs, 1, d + 1);
  atomic_store_explicit(&s->ready, 0, memory_order_relaxed);
  atomic_store_explicit(&s->parts[0], l->shape->k, memory_order_relaxed);
  for (unsigned i = 0; i < l->shape->k; ++i)
    atomic_store_explicit(&s->fors_parts[i], 2 * l->fparts, memory_order_relaxed);
  for (unsigned i = 0; i < d; ++i) {
    atomic_store_explicit(&s->parts[i + 1], 2 * l->xparts, memory_order_relaxed);
    atomic_store_explicit(&s->verify_deps[i], 2, memory_order_relaxed);
  }
  for (unsigned slot = fresh + 1; slot <= d; ++slot)
    if (!reduce_slot(s, slot)) return false;

  SLH_MARK(SLH_TREES_BEGIN);
  if (!dispatch(s, SIGN_TREES, 2 * (l->fors_jobs + l->xmss_jobs))) return false;
  SLH_MARK(SLH_RELEASE_BEGIN);
  /* Rebind the frozen stage to the request at release as well as before
   * the first tree. Each verify slot has a fail-closed, single-writer byte. */
  uint8_t rebound[DIGEST_BYTES] = {0};
  bool ok = s->plan[2] == s->layers
         && slhdsa_verify_prepare(s->set, hedged, s->sk, 4 * n, msg, msg_len, ctx, ctx_len,
                                  addrnd, n, s->plan, PLAN_BYTES, s->stage, l->sig_bytes, rebound)
         && equal_bytes(rebound, s->digest, DIGEST_BYTES)
         && slhdsa_release(s->set, s->diffs, d + 1, s->stage, l->sig_bytes, sig, l->sig_bytes);
  wipe(rebound, sizeof rebound);
  SLH_MARK(SLH_RELEASE_END);
  return ok;
}

int clever_slhdsa_signer_sign(Signer *s, const uint8_t *msg, size_t msg_len,
                              const uint8_t *ctx, size_t ctx_len,
                              const uint8_t *addrnd, size_t addrnd_len,
                              uint8_t *sig, size_t capacity, size_t *written) {
  if (!s || !sig || !valid_span(sig, capacity) || !valid_span(written, sizeof *written) ||
      (uintptr_t)written % _Alignof(size_t)) return CLEVER_SLHDSA_BAD_ARGUMENT;
  const Layout *l = &s->l;
  const size_t n = l->shape->n;
  const struct { const void *ptr; size_t len; } in[] = {
    {msg, msg_len}, {ctx, ctx_len}, {addrnd, addrnd_len}
  };
  if (overlaps(sig, capacity, written, sizeof *written) ||
      overlaps(s, l->total, sig, capacity) || overlaps(s, l->total, written, sizeof *written))
    return CLEVER_SLHDSA_BAD_ARGUMENT;
  for (size_t i = 0; i < sizeof in / sizeof in[0]; ++i) {
    if (!valid_span(in[i].ptr, in[i].len) || overlaps(s, l->total, in[i].ptr, in[i].len) ||
        overlaps(sig, capacity, in[i].ptr, in[i].len) ||
        overlaps(written, sizeof *written, in[i].ptr, in[i].len)) return CLEVER_SLHDSA_BAD_ARGUMENT;
  }
  *written = 0;
  if (ctx_len > 255 || (addrnd && addrnd_len != n)) {
    wipe(sig, capacity < l->sig_bytes ? capacity : l->sig_bytes);
    return CLEVER_SLHDSA_BAD_ARGUMENT;
  }
  if (capacity < l->sig_bytes) {
    wipe(sig, capacity);
    return CLEVER_SLHDSA_BAD_ARGUMENT;
  }
  int lock = pthread_mutex_trylock(&s->request);
  if (lock) return lock == EBUSY ? CLEVER_SLHDSA_BUSY : CLEVER_SLHDSA_THREAD_ERROR;

  if (!msg) msg = &empty_input;
  if (!ctx) ctx = &empty_input;
  SLH_MARK(SLH_PREPARE_BEGIN);
  bool ok = sign_request(s, msg, msg_len, ctx, ctx_len, addrnd, sig);
  if (ok) *written = l->sig_bytes;
  else wipe(sig, l->sig_bytes);
  wipe(s->plan, l->work_bytes);
  pthread_mutex_unlock(&s->request);
  SLH_MARK(SLH_CLEANUP_END);
  return ok ? CLEVER_SLHDSA_OK : CLEVER_SLHDSA_FAULT;
}

void clever_slhdsa_signer_free(Signer *s) {
  if (!s) return;
  atomic_store(&s->generation, 0);
  wake_workers(s);
  for (unsigned i = 0; i < s->started; ++i) pthread_join(s->workers[i], NULL);
  pthread_cond_destroy(&s->done);
  pthread_cond_destroy(&s->work);
  pthread_mutex_destroy(&s->pool);
  pthread_mutex_destroy(&s->request);
  wipe(s, s->l.total);
  free(s);
}
