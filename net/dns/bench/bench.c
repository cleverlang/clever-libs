// The benchmark: the same inputs through Clever (dist C at -O3 -mcpu=native), hickory-proto
// 0.26.3 (--release, lto, target-cpu=native), ldns 1.9.2 and c-ares 1.34.9 (from source,
// -O3 -mcpu=native) and libknot 3.6.2 (Homebrew). Rounds are paired: in every round each
// implementation runs each workload once, in a rotating order; each run lasts about
// TARGET_NS. One JSON object per line on stdout: workload, implementation, round, ns per
// operation.
//   out/bench/bench ROUNDS
#include <ares.h>
#include <ldns/ldns.h>
#include <libknot/libknot.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "clever_dns.h"

int64_t hickory_parse(const uint8_t *m, size_t n);
int64_t hickory_reencode(const uint8_t *m, size_t n, uint8_t *out, size_t cap);
void *hickory_verify_setup(const uint8_t *m, size_t n, const uint8_t *k, size_t kn, uint16_t tag);
int hickory_verify(const void *c);

#define TARGET_NS 20000000ull
static uint64_t now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
static volatile uint64_t sink;

typedef struct { uint8_t *b; size_t n; } buf_t;
static buf_t load(const char *name) {
  char p[512];
  snprintf(p, sizeof p, "bench/vectors/%s", name);
  FILE *f = fopen(p, "rb");
  if (!f) { fprintf(stderr, "bench: no %s\n", p); exit(2); }
  buf_t r = {malloc(1 << 20), 0};
  r.n = fread(r.b, 1, 1 << 20, f);
  fclose(f);
  return r;
}

static uint8_t idx[8224], idx2[8224], out[70000], nb[256], rdb[70000];
static uint8_t work[196608];

// ---- parse ----------------------------------------------------------------------------------
static int64_t p_clever(const uint8_t *m, size_t n) { return (int64_t)dns_parse(m, n, idx, sizeof idx); }
// the same, then every owner decompressed and every RDATA expanded (closer to the work of a
// library that builds owned records)
static int64_t p_clever_full(const uint8_t *m, size_t n) {
  uint64_t r = dns_parse(m, n, idx, sizeof idx);
  if (r >> 63) return -1;
  uint64_t acc = 0;
  for (uint64_t i = 0; i < r; i++) {
    const uint8_t *e = idx + 32 + 16 * i;
    acc += dns_name_read(m, n, (uint64_t)(e[0] | (e[1] << 8)), nb, sizeof nb, 0);
    acc += dns_rdata_expand(m, n, idx, sizeof idx, i, rdb, sizeof rdb, 0);
  }
  sink += acc;
  return (int64_t)r;
}
static int64_t p_hickory(const uint8_t *m, size_t n) { return hickory_parse(m, n); }
static int64_t p_ldns(const uint8_t *m, size_t n) {
  ldns_pkt *p = NULL;
  if (ldns_wire2pkt(&p, m, n) != LDNS_STATUS_OK) return -1;
  int64_t r = (int64_t)ldns_pkt_ancount(p);
  ldns_pkt_free(p);
  return r;
}
static uint8_t kbuf[70000];
static int64_t p_knot(const uint8_t *m, size_t n) {
  memcpy(kbuf, m, n);
  knot_pkt_t *p = knot_pkt_new(kbuf, (uint16_t)n, NULL);
  if (!p) return -1;
  int r = knot_pkt_parse(p, 0);
  knot_pkt_free(p);
  return r == KNOT_EOK ? 1 : -1;
}
static int64_t p_cares(const uint8_t *m, size_t n) {
  ares_dns_record_t *rec = NULL;
  if (ares_dns_parse(m, n, 0, &rec) != ARES_SUCCESS) return -1;
  ares_dns_record_destroy(rec);
  return 1;
}

// ---- parse and encode again (compressed) ----------------------------------------------------
static int64_t e_clever(const uint8_t *m, size_t n) {
  if (dns_parse(m, n, idx, sizeof idx) >> 63) return -1;
  return (int64_t)dns_encode(out, sizeof out, m, n, idx, sizeof idx);
}
static int64_t e_hickory(const uint8_t *m, size_t n) { return hickory_reencode(m, n, out, sizeof out); }
static int64_t e_ldns(const uint8_t *m, size_t n) {
  ldns_pkt *p = NULL;
  if (ldns_wire2pkt(&p, m, n) != LDNS_STATUS_OK) return -1;
  uint8_t *w = NULL;
  size_t wl = 0;
  ldns_status s = ldns_pkt2wire(&w, p, &wl);
  ldns_pkt_free(p);
  free(w);
  return s == LDNS_STATUS_OK ? (int64_t)wl : -1;
}

typedef int64_t (*fn_t)(const uint8_t *, size_t);
typedef struct { const char *name; fn_t f; } impl_t;

static double time_one(fn_t f, const buf_t *ms, int nm) {
  uint64_t iters = 1, t;
  for (;;) {   // calibrate
    uint64_t t0 = now_ns();
    for (uint64_t i = 0; i < iters; i++) sink += (uint64_t)f(ms[i % nm].b, ms[i % nm].n);
    t = now_ns() - t0;
    if (t > TARGET_NS / 8) break;
    iters *= 2;
  }
  iters = iters * TARGET_NS / (t ? t : 1) + 1;
  uint64_t t0 = now_ns();
  for (uint64_t i = 0; i < iters; i++) sink += (uint64_t)f(ms[i % nm].b, ms[i % nm].n);
  return (double)(now_ns() - t0) / (double)iters;
}

// ---- signature verification over a parsed RRset -----------------------------------------------
typedef struct {
  buf_t m, k;
  uint16_t tag;
  uint64_t sig_i, key_i;
  void *hk;
  ldns_rr_list *lset, *lkeys;
  ldns_rr *lsig;
} vcase_t;
static vcase_t vc[3];
static const int ALGS[3] = {8, 13, 15};
static uint8_t vidx[3][8224], vkidx[3][8224];
static int cur;
static const uint32_t NOW = 1800000000u;
static int64_t v_clever(const uint8_t *m, size_t n) {
  (void)m; (void)n;
  vcase_t *c = &vc[cur];
  return (int64_t)dns_verify_rrsig(c->m.b, c->m.n, vidx[cur], sizeof vidx[cur], c->sig_i, c->k.b, c->k.n, vkidx[cur], sizeof vkidx[cur], c->key_i, NOW, work, sizeof work);
}
static int64_t v_hickory(const uint8_t *m, size_t n) { (void)m; (void)n; return hickory_verify(vc[cur].hk); }
static int64_t v_ldns(const uint8_t *m, size_t n) {
  (void)m; (void)n;
  vcase_t *c = &vc[cur];
  return ldns_verify_rrsig_keylist_time(c->lset, c->lsig, c->lkeys, NOW, NULL) == LDNS_STATUS_OK ? 0 : 1;
}

static void setup_verify(void) {
  for (int a = 0; a < 3; a++) {
    char s[32];
    vcase_t *c = &vc[a];
    snprintf(s, sizeof s, "sig%d.bin", ALGS[a]); c->m = load(s);
    snprintf(s, sizeof s, "key%d.bin", ALGS[a]); c->k = load(s);
    snprintf(s, sizeof s, "tag%d.bin", ALGS[a]); buf_t t = load(s);
    c->tag = (uint16_t)(t.b[0] | (t.b[1] << 8));
    uint64_t n1 = dns_parse(c->m.b, c->m.n, vidx[a], sizeof vidx[a]);
    uint64_t n2 = dns_parse(c->k.b, c->k.n, vkidx[a], sizeof vkidx[a]);
    for (uint64_t i = 0; i < n1; i++) if ((vidx[a][32 + 16 * i + 2] | (vidx[a][32 + 16 * i + 3] << 8)) == 46) c->sig_i = i;
    c->key_i = 0;
    (void)n2;
    c->hk = hickory_verify_setup(c->m.b, c->m.n, c->k.b, c->k.n, c->tag);
    ldns_pkt *pm = NULL, *pk = NULL;
    ldns_wire2pkt(&pm, c->m.b, c->m.n);
    ldns_wire2pkt(&pk, c->k.b, c->k.n);
    ldns_rr_list *ans = ldns_pkt_answer(pm);
    c->lset = ldns_rr_list_new();
    for (size_t i = 0; i < ldns_rr_list_rr_count(ans); i++) {
      ldns_rr *rr = ldns_rr_list_rr(ans, i);
      if (ldns_rr_get_type(rr) == LDNS_RR_TYPE_RRSIG) c->lsig = ldns_rr_clone(rr);
      else ldns_rr_list_push_rr(c->lset, ldns_rr_clone(rr));
    }
    c->lkeys = ldns_rr_list_clone(ldns_pkt_answer(pk));
    cur = a;
    if (v_clever(NULL, 0) != 0 || !c->hk || v_hickory(NULL, 0) != 0 || v_ldns(NULL, 0) != 0) {
      fprintf(stderr, "bench: alg %d does not verify everywhere (clever %lld, hickory %p/%d, ldns %lld)\n", ALGS[a],
              (long long)v_clever(NULL, 0), c->hk, c->hk ? v_hickory(NULL, 0) : -1, (long long)v_ldns(NULL, 0));
      exit(3);
    }
  }
}

int main(int argc, char **argv) {
  int rounds = argc > 1 ? atoi(argv[1]) : 15;
  const char *files[] = {"query.bin", "answer.bin", "signed.bin"};
  buf_t msgs[3];
  for (int i = 0; i < 3; i++) msgs[i] = load(files[i]);
  // the corpus: length-prefixed messages
  buf_t cb = load("corpus.bin");
  static buf_t corpus[4096];
  int nc = 0;
  for (size_t p = 0; p + 2 <= cb.n && nc < 4096;) {
    size_t l = (size_t)(cb.b[p] << 8 | cb.b[p + 1]);
    corpus[nc].b = cb.b + p + 2; corpus[nc].n = l; nc++;
    p += 2 + l;
  }
  impl_t parse[] = {{"clever", p_clever}, {"clever+expand", p_clever_full}, {"hickory", p_hickory},
                    {"ldns", p_ldns}, {"knot", p_knot}, {"c-ares", p_cares}};
  impl_t enc[] = {{"clever", e_clever}, {"hickory", e_hickory}, {"ldns", e_ldns}};
  impl_t ver[] = {{"clever", v_clever}, {"hickory", v_hickory}, {"ldns", v_ldns}};
  const int NP = 6, NE = 3, NV = 3;
  // every implementation must accept every input before anything is timed
  for (int i = 0; i < NP; i++) {
    for (int w = 0; w < 3; w++) if (parse[i].f(msgs[w].b, msgs[w].n) < 0) { fprintf(stderr, "bench: %s rejects %s\n", parse[i].name, files[w]); return 3; }
  }
  // the corpus: only messages every implementation accepts (the timing compares equal work)
  int kept = 0;
  for (int c = 0; c < nc; c++) {
    int all = 1;
    for (int i = 0; i < NP; i++) if (parse[i].f(corpus[c].b, corpus[c].n) < 0) all = 0;
    for (int i = 0; i < NE; i++) if (enc[i].f(corpus[c].b, corpus[c].n) < 0) all = 0;
    if (all) corpus[kept++] = corpus[c];
  }
  fprintf(stderr, "bench: corpus %d messages, %d accepted by every implementation\n", nc, kept);
  nc = kept;
  setup_verify();
  for (int r = 0; r < rounds; r++) {
    for (int w = 0; w < 4; w++) {
      const char *wn = w < 3 ? files[w] : "corpus";
      const buf_t *ms = w < 3 ? &msgs[w] : corpus;
      int nm = w < 3 ? 1 : nc;
      for (int k = 0; k < NP; k++) {
        int i = (k + r) % NP;
        printf("{\"op\":\"parse\",\"input\":\"%s\",\"impl\":\"%s\",\"round\":%d,\"ns\":%.2f}\n", wn, parse[i].name, r, time_one(parse[i].f, ms, nm));
      }
      for (int k = 0; k < NE; k++) {
        int i = (k + r) % NE;
        printf("{\"op\":\"parse+encode\",\"input\":\"%s\",\"impl\":\"%s\",\"round\":%d,\"ns\":%.2f}\n", wn, enc[i].name, r, time_one(enc[i].f, ms, nm));
      }
    }
    for (int a = 0; a < 3; a++) {
      cur = a;
      for (int k = 0; k < NV; k++) {
        int i = (k + r) % NV;
        printf("{\"op\":\"verify\",\"input\":\"alg%d\",\"impl\":\"%s\",\"round\":%d,\"ns\":%.2f}\n", ALGS[a], ver[i].name, r, time_one(ver[i].f, msgs, 1));
      }
    }
    fflush(stdout);
  }
  return (int)(sink & 0);
}
