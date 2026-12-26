/* From the repo root (run ASan/UBSan and TSan separately):
 * cc -std=c11 -O1 -g -Wall -Wextra -Werror -pthread -Ibindings/c -Iinclude \
 *   -fsanitize=address,undefined bindings/c/tests/test_slhdsa_signer_mock.c -o /tmp/test-slh
 * /tmp/test-slh
 * Repeat with -fsanitize=thread.
 */
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stddef.h>

static void expect_bytes(const uint8_t *buf, size_t len, uint8_t value) {
  for (size_t i = 0; i < len; ++i) assert(buf[i] == value);
}

/* Interpose on this translation unit only. Check the full allocation at
 * free, including constructor rollback, and count successful starts/joins. */
static size_t allocated_bytes;
static int live_workers, starts_before_failure = -1;
static bool fail_alloc;
static void *mock_alloc(size_t alignment, size_t bytes) {
  assert(bytes % alignment == 0 && allocated_bytes == 0);
  if (fail_alloc) return NULL;
  void *p = aligned_alloc(alignment, bytes);
  assert(p);
  allocated_bytes = bytes;
  return p;
}
static void mock_free(void *p) {
  assert(allocated_bytes && !live_workers);
  expect_bytes(p, allocated_bytes, 0);
  allocated_bytes = 0;
  free(p);
}
/* Hold one worker outside the pool across several whole generations. A
 * dispatch that waits for every worker will hit the timed wait below. */
static pthread_mutex_t start_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t start_cond = PTHREAD_COND_INITIALIZER;
static bool delay_start;
static void *(*delayed_entry)(void *);
static void *delayed_worker(void *arg) {
  struct timespec deadline;
  assert(timespec_get(&deadline, TIME_UTC) == TIME_UTC);
  deadline.tv_sec += 15;
  pthread_mutex_lock(&start_lock);
  while (delay_start) assert(!pthread_cond_timedwait(&start_cond, &start_lock, &deadline));
  pthread_mutex_unlock(&start_lock);
  return delayed_entry(arg);
}
static int mock_start(pthread_t *t, const pthread_attr_t *a, void *(*fn)(void *), void *arg) {
  if (starts_before_failure == 0) return EAGAIN;
  if (starts_before_failure > 0) --starts_before_failure;
  if (delay_start) {
    assert(!live_workers);
    delayed_entry = fn;
    fn = delayed_worker;
  }
  int rc = pthread_create(t, a, fn, arg);
  if (rc == 0) ++live_workers;
  return rc;
}
static int mock_join(pthread_t t, void **value) {
  int rc = pthread_join(t, value);
  assert(rc == 0 && live_workers > 0);
  --live_workers;
  return rc;
}
#define aligned_alloc mock_alloc
#define free mock_free
#define pthread_create mock_start
#define pthread_join mock_join
#include "clever_pq_signer.c"
#undef pthread_join
#undef pthread_create
#undef free
#undef aligned_alloc

/* Independent FIPS 205 dimensions for the kernel stubs. */
typedef struct {
  unsigned n, d, h, a, k, f, sig;
} Spec;
static const Spec specs[] = {
  {16,7,9,12,14,4,7856}, {16,22,3,6,33,1,17088},
  {24,7,9,14,17,16,16224}, {24,22,3,8,33,1,35664},
  {32,8,8,14,22,16,29792}, {32,17,4,9,35,1,49856}
};
static Spec spec(uint8_t set) { assert(set >= 1 && set <= 12); return specs[(set - 1) % 6]; }
static unsigned wots(Spec p) { return (2 * p.n + 3) * p.n; }
static uint8_t mark(unsigned i) { return (uint8_t)(1 + i % 251); }
static void keygen(unsigned n, uint8_t *pk, uint8_t *sk, const uint8_t *a, const uint8_t *b,
                   const uint8_t *c) {
  memcpy(pk, c, n);
  for (unsigned i = 0; i < n; ++i) pk[n+i] = a[i] ^ c[i];
  memcpy(sk, a, n);
  memcpy(sk+n, b, n);
  memcpy(sk+2*n, pk, 2*n);
}
#define MOCK_KG(tag, n) void pq_slhdsa_##tag##_keygen_internal(uint8_t *pk, uint8_t *sk, \
  const uint8_t *a, const uint8_t *b, const uint8_t *c) { keygen(n, pk, sk, a, b, c); }
#define BOTH(shape, n) MOCK_KG(sha2_##shape, n) MOCK_KG(shake_##shape, n)
BOTH(128s, 16) BOTH(128f, 16) BOTH(192s, 24) BOTH(192f, 24) BOTH(256s, 32) BOTH(256f, 32)
#undef BOTH
#undef MOCK_KG

enum Fault { CLEAN, PREP, FORS, FORS_TWIN, TREE, REDUCE, WOTS, VERIFY_BIND, VERIFY_PREP, VERIFY_SLOT, VERIFY_DIFF, RELEASE, BUILD, LINK };
static enum Fault fault;
static atomic_bool gate_enabled;
static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static unsigned arrived;
static bool opened, wait_for_verify, verified;
static unsigned prepare_hits;
/* Each successful prepare resets the independent once-per-job counters.
 * Cache jobs additionally test per-entry ownership via zeroed output rows. */
static atomic_uint fors_hits[704], tree_hits[256], wots_hits[22], verify_hits[23];
#define IN(x) const uint8_t *x, uint64_t x##_len
#define OUT(x) uint8_t *x, uint64_t x##_len

bool slhdsa_prepare(uint8_t set, uint8_t layers, bool hedged, IN(sk), IN(msg), IN(ctx),
                    IN(addrnd), OUT(plan)) {
  Spec p = spec(set);
  assert(sk && sk_len == 4*p.n && msg && ctx && ctx_len <= 255 && addrnd && addrnd_len == p.n);
  assert(plan && plan_len == 96 && layers <= 2);
  if (!hedged) expect_bytes(addrnd, p.n, 0);
  expect_bytes(plan, plan_len, 0);
  for (unsigned i = 0; i < 2*p.k*p.f; ++i) atomic_store(&fors_hits[i], 0);
  for (unsigned i = 0; i < sizeof tree_hits / sizeof tree_hits[0]; ++i) atomic_store(&tree_hits[i], 0);
  for (unsigned i = 0; i < p.d; ++i) atomic_store(&wots_hits[i], 0);
  for (unsigned i = 0; i <= p.d; ++i) atomic_store(&verify_hits[i], 0);
  prepare_hits = 0;
  plan[0] = 1;
  plan[1] = set;
  plan[2] = layers;
  plan[3] = hedged;
  plan[4] = (msg_len ? msg[0] : 0) ^ (ctx_len ? ctx[0] : 0) ^ addrnd[0];
  return fault != PREP;
}

bool slhdsa_xmss_job(uint8_t set, uint8_t phase, IN(sk), IN(plan), uint32_t layer,
                     uint32_t part, IN(wots_input), OUT(row)) {
  Spec p = spec(set);
  assert(sk && sk_len == 4*p.n && plan_len == 96 && plan[1] == set && wots_input);
  assert(phase == 1 && layer < p.d-(plan[2] == 2) && part == 0 && wots_input_len == p.n);
  assert(atomic_fetch_add(&wots_hits[layer], 1) == 0);
  expect_bytes(wots_input, p.n, mark(layer));
  assert(row_len == wots(p));
  expect_bytes(row, row_len, 0);
  memset(row, mark(layer), row_len);
  return fault != WOTS || layer != 0;
}

bool slhdsa_packed_tree(uint8_t set, bool fors, uint32_t height, uint32_t index,
                        uint32_t part, bool twin, bool prefer_x4, IN(sk), IN(plan),
                        OUT(root), OUT(path)) {
  (void)prefer_x4;
  Spec p = spec(set);
  assert(sk && sk_len == 4*p.n && plan_len == 96 && plan[1] == set && root_len == p.n);
  unsigned fh = p.a < 10 ? p.a : 10;
  unsigned xh = p.h < 5 ? p.h : 5;
#ifndef CLEVER_SLHDSA_COARSE_XMSS
  if (set <= 6 && p.h <= 4) xh = 2;
#endif
  if (set == 11) xh = 4;
  assert(height == (fors ? fh : xh));
  unsigned full = fors ? p.a : p.h;
  unsigned parts = 1u << (full - height);
  unsigned count = fors ? p.k : p.d - plan[2];
  assert(index < count && part < parts && path_len == (height + fors)*p.n);
  unsigned id = index * parts + part;
  atomic_uint *hit = fors ? fors_hits : tree_hits;
  assert(atomic_fetch_add(&hit[2*id + twin], 1) == 0);
  if (wait_for_verify && !fors && index == 0 && !part && !twin) {
    /* An unrelated layer must verify while this tree is outstanding. */
    struct timespec deadline;
    assert(timespec_get(&deadline, TIME_UTC) == TIME_UTC);
    deadline.tv_sec += 5;
    pthread_mutex_lock(&gate);
    while (!verified) assert(!pthread_cond_timedwait(&changed, &gate, &deadline));
    pthread_mutex_unlock(&gate);
  }
  if (fors && atomic_load(&gate_enabled)) {
    pthread_mutex_lock(&gate);
    if (!opened) {
      ++arrived;
      pthread_cond_broadcast(&changed);
      while (!opened) pthread_cond_wait(&changed, &gate);
    }
    pthread_mutex_unlock(&gate);
  }
  expect_bytes(root, root_len, 0);
  memset(root, mark(id + (twin && (!fors || fault == FORS_TWIN))), root_len);
  if (!twin && part == plan[4] % parts) {
    expect_bytes(path, path_len, 0);
    memset(path, plan[4], path_len);
  }
  return (fault != (fors ? FORS : TREE) || id != 0 || !twin);
}

bool slhdsa_cache_build_job(uint8_t set, uint8_t layers, uint8_t phase, IN(sk),
                            uint32_t entry, IN(link_nodes), OUT(row)) {
  Spec p = spec(set);
  unsigned b = 1u << p.h;
  assert(layers >= 1 && layers <= 2 && sk_len == 4*p.n && link_nodes);
  expect_bytes(row, row_len, 0);
  if (!phase) {
    assert(entry < (layers == 2 ? b+1 : 1) && !link_nodes_len && row_len == (2*b-1)*p.n);
    memset(row, mark(entry), row_len);
    if (entry == 0) {
      memcpy(row, sk + 3*p.n, p.n);
      for (unsigned i = 0; i < b; ++i) memset(row + (b-1+i)*p.n, mark(i+17), p.n);
    }
    return fault != BUILD || entry != 0;
  }
  assert(phase == 1 && layers == 2 && entry < b && link_nodes_len == 2*p.n && row_len == wots(p));
  expect_bytes(link_nodes, p.n, mark(entry+1));
  expect_bytes(link_nodes+p.n, p.n, mark(entry+17));
  memset(row, mark(entry+3), row_len);
  return fault != LINK || entry != 0;
}

bool slhdsa_reduce_fors_tree(uint8_t set, uint32_t tree, IN(sk), IN(plan), IN(rows),
                             OUT(pair), OUT(path)) {
  Spec p = spec(set);
  assert(sk && sk_len == 4*p.n && plan_len == 96 && tree < p.k && pair_len == 2*p.n);
  assert(rows_len == 2*p.f*p.n && path_len == p.a*p.n);
  for (unsigned i = 0; i < p.f; ++i) {
    unsigned id = tree*p.f + i;
    expect_bytes(rows+2*i*p.n, p.n, mark(id));
    expect_bytes(rows+(2*i+1)*p.n, p.n, mark(id + (fault == FORS_TWIN)));
  }
  unsigned low = 10*p.n;
  expect_bytes(path, low, plan[4]);
  memset(path+low, plan[4], path_len-low);
  memcpy(pair, rows, pair_len);
  return true;
}

bool slhdsa_reduce_slot(uint8_t set, uint32_t slot, uint32_t height, IN(sk), IN(plan),
                        IN(rows), IN(cache), OUT(root), OUT(stage)) {
  Spec p = spec(set);
  unsigned fresh = p.d - plan[2], parts = slot ? 1u << (p.h - height) : p.f;
  unsigned count = slot ? (slot <= fresh ? parts : 0) : p.k * parts;
  assert(sk_len == 4*p.n && plan_len == 96 && slot <= p.d && stage_len == p.sig);
  assert(root_len == p.n && rows_len == 2 * count * p.n);
  unsigned b = 1u << p.h;
  unsigned trees = plan[2] == 2 ? 1 + b : plan[2];
  assert(cache_len == (trees ? 2*p.n + trees*(2*b-1)*p.n : 0) + (plan[2] == 2 ? b*wots(p) : 0));
  if (cache_len) assert(!memcmp(cache, sk+2*p.n, 2*p.n));
  for (unsigned i = 0; i < count; ++i) {
    unsigned id = slot ? (slot - 1)*parts+i : i;
    expect_bytes(rows+2*i*p.n, p.n, mark(id));
    expect_bytes(rows+(2*i+1)*p.n, p.n, mark(id+(slot != 0)));
  }
  unsigned ht = (1+p.k*(1+p.a))*p.n;
  if (!slot) {
    expect_bytes(stage + p.n, p.k * (1 + p.a) * p.n, plan[4]);
  } else {
    uint8_t *start = stage + ht + (slot-1)*(wots(p)+p.h*p.n);
    uint8_t *path = start + wots(p);
    unsigned low = slot <= fresh ? height*p.n : 0;
    expect_bytes(path, low, plan[4]);
    memset(path+low, plan[4], p.h*p.n-low);
    if (slot == p.d && plan[2] == 2) memset(start, plan[4], wots(p));
  }
  memset(root, mark(slot), p.n);
  return fault != REDUCE;
}

bool slhdsa_verify_prepare(uint8_t set, bool hedged, IN(sk), IN(msg), IN(ctx),
                           IN(addrnd), IN(plan), IN(stage), uint8_t *digest) {
  Spec p = spec(set);
  assert(sk && sk_len == 4*p.n && plan_len == 96 && plan[1] == set);
  assert(hedged == (plan[3] != 0) && msg && ctx && addrnd && addrnd_len == p.n);
  assert(stage_len == p.sig);
  assert(plan[4] == ((msg_len ? msg[0] : 0) ^ (ctx_len ? ctx[0] : 0) ^ addrnd[0]));
  assert(stage[0] == plan[4]);
  expect_bytes(stage+1, p.n-1, 0);
  digest[0] = plan[4];
  digest[1] = plan[2];
  ++prepare_hits;
  return (fault != VERIFY_BIND || prepare_hits != 1) && (fault != VERIFY_PREP || prepare_hits != 2);
}

bool slhdsa_verify_slot(uint8_t set, uint32_t slot, IN(sk), const uint8_t *digest,
                        IN(stage), IN(inputs), uint8_t *diff) {
  Spec p = spec(set);
  assert(sk && sk_len == 4*p.n && slot <= p.d && stage_len == p.sig && inputs_len == p.d*p.n);
  assert(atomic_fetch_add(&verify_hits[slot], 1) == 0);
  assert(*diff == 1);
  unsigned off = (1+p.k*(1+p.a))*p.n;
  if (slot) {
    unsigned layer = slot - 1;
    off += layer * (wots(p) + p.h*p.n);
    expect_bytes(inputs + layer*p.n, p.n, mark(layer));
    if (slot < p.d) expect_bytes(inputs + slot*p.n, p.n, mark(slot));
    expect_bytes(stage+off, wots(p), layer < p.d-(digest[1] == 2) ? mark(layer) : digest[0]);
    expect_bytes(stage+off+wots(p), p.h*p.n, digest[0]);
  } else {
    expect_bytes(inputs, p.n, mark(0));
    expect_bytes(stage+p.n, off-p.n, digest[0]);
  }
  if (wait_for_verify && slot == 3) {
    pthread_mutex_lock(&gate);
    verified = true;
    pthread_cond_signal(&changed);
    pthread_mutex_unlock(&gate);
  }
  *diff = fault == VERIFY_DIFF && slot == 1;
  return fault != VERIFY_SLOT || slot != 1;
}

bool slhdsa_release(uint8_t set, IN(diffs), IN(stage), OUT(sig)) {
  Spec p = spec(set);
  assert(diffs_len == p.d + 1 && stage_len == p.sig && sig_len == p.sig);
  for (unsigned i = 0; i <= p.d; ++i) {
    assert(atomic_load(&verify_hits[i]) == 1);
    if (diffs[i]) return false;
  }
  memcpy(sig, stage, sig_len);
  return fault != RELEASE; /* mock failure after dirtying the output */
}

#undef IN
#undef OUT

static uint8_t sk[128], sig[49857];
static Signer *make(uint8_t set, unsigned t, unsigned l) {
  Signer *s = NULL;
  assert(!clever_slhdsa_signer_new(&s, set, sk, 4*spec(set).n, t, l));
  assert(allocated_bytes == clever_slhdsa_signer_bytes(set, (uint8_t)l));
  assert(live_workers == (int)t - 1);
  return s;
}
static void sign_check(Signer *s, bool hedged, int expected) {
  unsigned epoch = atomic_load(&s->generation);
  size_t written = 1;
  uint8_t msg = 7, ctx[255] = {9}, rnd[32] = {1};
  Spec p = spec(s->set);
  memset(sig, 0xca, p.sig+1);
  int rc = clever_slhdsa_signer_sign(s, hedged ? &msg : NULL, hedged ? 1 : 0,
                                     ctx, sizeof ctx, hedged ? rnd : NULL, hedged ? p.n : 0,
                                     sig, p.sig+1, &written);
  assert(rc == expected && sig[p.sig] == 0xca);
  assert(written == (rc == 0 ? p.sig : 0));
  if (rc) expect_bytes(sig, p.sig, 0);
  else assert(sig[0] == (hedged ? (7 ^ 9 ^ 1) : 9));
  expect_bytes(s->plan, s->l.work_bytes, 0);
  if (!rc) assert(atomic_load(&s->generation) == epoch + (s->started != 0));
}
static void *busy_sign(void *arg) { sign_check(arg, true, 0); return NULL; }

static void contention(Signer *s) {
  atomic_store(&gate_enabled, true);
  pthread_t thread;
  assert(!pthread_create(&thread, NULL, busy_sign, s));
  pthread_mutex_lock(&gate);
  struct timespec deadline;
  assert(timespec_get(&deadline, TIME_UTC) == TIME_UTC);
  deadline.tv_sec += 15;
  while (arrived < 4) assert(!pthread_cond_timedwait(&changed, &gate, &deadline));
  size_t written = 99;
  uint8_t other[7856];
  assert(clever_slhdsa_signer_sign(s, NULL, 0, NULL, 0, NULL, 0, other, sizeof other, &written)
         == CLEVER_SLHDSA_BUSY && written == 0);
  opened = true;
  pthread_cond_broadcast(&changed);
  pthread_mutex_unlock(&gate);
  assert(!pthread_join(thread, NULL));
  atomic_store(&gate_enabled, false);
}

static void bad_args(Signer *s) {
  uint8_t short_buf[8] = {1,2,3,4,5,6,7,8}, ctx[256] = {0};
  size_t len = 123;
  assert(clever_slhdsa_signer_sign(s, NULL, 0, NULL, 0, NULL, 0, short_buf, 7, &len) == -1);
  expect_bytes(short_buf, 7, 0);
  assert(short_buf[7] == 8 && len == 0);
  memset(sig, 0xa5, sizeof sig);
  len = 123;
  assert(clever_slhdsa_signer_sign(s, sig+1, 1, NULL, 0, NULL, 0, sig, 7856, &len) == -1);
  assert(clever_slhdsa_signer_sign(s, (uint8_t *)&len, 1, NULL, 0, NULL, 0, sig, 7856, &len) == -1);
  assert(clever_slhdsa_signer_sign(s, NULL, 1, NULL, 0, NULL, 0, sig, 7856, &len) == -1);
  assert(clever_slhdsa_signer_sign(s, NULL, 0, NULL, 0, NULL, 0, (uint8_t *)s, 1, &len) == -1);
  assert(len == 123);
  expect_bytes(sig, sizeof sig, 0xa5);
  assert(clever_slhdsa_signer_sign(s, NULL, 0, ctx, sizeof ctx, NULL, 0, sig, 7856, &len) == -1);
  assert(clever_slhdsa_signer_sign(s, NULL, 0, NULL, 0, ctx, 0, sig, 7856, &len) == -1);
  assert(clever_slhdsa_signer_sign(s, NULL, 0, NULL, 0, NULL, 16, sig, 7856, &len) == -1);
  expect_bytes(sig, 7856, 0);
  expect_bytes(sig + 7856, sizeof sig - 7856, 0xa5);
}

int main(void) {
  for (uint8_t set = 1; set <= 12; ++set) {
    Spec p = spec(set);
    for (unsigned i = 0; i < 3*p.n; ++i) sk[i] = mark(i);
    for (unsigned i = 0; i < p.n; ++i) sk[3*p.n+i] = sk[i] ^ sk[2*p.n+i];
    for (unsigned l = 0; l <= 2; ++l) {
      Signer *s = make(set, l == 0 ? 1 : l == 1 ? 4 : 16, l);
      sign_check(s, false, 0);
      sign_check(s, true, 0);
      clever_slhdsa_signer_free(s);
    }
  }
  memset(sk, 0, sizeof sk);
  for (unsigned t = 1; t <= 18; ++t) {
    Signer *s = make(2, t, 0);
    for (unsigned i = 0; i < 8; ++i) sign_check(s, i % 2, 0);
    clever_slhdsa_signer_free(s);
  }
  delay_start = true;
  Signer *delayed = make(2, 2, 2);
  for (unsigned i = 0; i < 16; ++i) sign_check(delayed, i % 2, 0);
  pthread_mutex_lock(&start_lock);
  delay_start = false;
  pthread_cond_signal(&start_cond);
  pthread_mutex_unlock(&start_lock);
  for (unsigned i = 0; i < 16; ++i) sign_check(delayed, i % 2, 0);
  clever_slhdsa_signer_free(delayed);

  Signer *s = make(1, 18, 2);
  wait_for_verify = true;
  sign_check(s, true, 0);
  wait_for_verify = false;
  contention(s);
  bad_args(s);
  for (enum Fault f = PREP; f <= RELEASE; ++f) {
    fault = f;
    sign_check(s, true, CLEVER_SLHDSA_FAULT);
    fault = CLEAN;
    sign_check(s, false, 0);
  }
  s->cache[0] ^= 1;
  sign_check(s, false, CLEVER_SLHDSA_FAULT);
  clever_slhdsa_signer_free(s);

  for (enum Fault f = BUILD; f <= LINK; ++f) {
    fault = f;
    assert(clever_slhdsa_signer_new(&s, 1, sk, 64, 16, 2) == CLEVER_SLHDSA_FAULT && !s);
    assert(!allocated_bytes && !live_workers);
  }
  fault = CLEAN;
  sk[63] ^= 1;
  assert(clever_slhdsa_signer_new(&s, 1, sk, 64, 3, 0) == CLEVER_SLHDSA_FAULT && !s);
  starts_before_failure = 2;
  assert(clever_slhdsa_signer_new(&s, 1, sk, 64, 16, 2) == CLEVER_SLHDSA_THREAD_ERROR && !s);
  assert(!live_workers && !allocated_bytes);
  fail_alloc = true;
  assert(clever_slhdsa_signer_new(&s, 1, sk, 64, 1, 0) == CLEVER_SLHDSA_NO_MEMORY && !s);
  assert(!clever_slhdsa_signer_bytes(0, 0) && !clever_slhdsa_signer_bytes(13, 0) &&
         !clever_slhdsa_signer_bytes(1, 3));
  assert(clever_slhdsa_signer_new(&s, 1, sk, 63, 1, 0) == -1 && !s);
  assert(clever_slhdsa_signer_new(&s, 1, sk, 64, 0, 0) == -1 && !s);
  assert(clever_slhdsa_signer_new(&s, 1, sk, 64, 19, 0) == -1 && !s);
  assert(clever_slhdsa_signer_new(&s, 1, sk, 64, 1, 256) == -1 && !s);
  clever_slhdsa_signer_free(NULL);
  puts("PASS: all sets/layers, threads 1..18, one epoch, dependency order, job spans and claims, BUSY, faults, rollback and wipes");
  return 0;
}
