/* Private kernel ABI. The scheduler owns the plan, rows, verification results,
 * and candidate and enforces their ordering and lifetimes. Use the public
 * Signer in clever_pq_signer.h for request handling. */
#ifndef CLEVER_PQ_SIGNER_JOBS_H
#define CLEVER_PQ_SIGNER_JOBS_H

#include <stdbool.h>
#include <stdint.h>

#define SLH_IN(x) const uint8_t *x, uint64_t x##_len
#define SLH_OUT(x) uint8_t *x, uint64_t x##_len

bool slhdsa_prepare(uint8_t set, uint8_t layers, bool hedged, SLH_IN(sk), SLH_IN(msg),
                    SLH_IN(ctx), SLH_IN(addrnd), SLH_OUT(plan));
bool slhdsa_fors_job(uint8_t set, SLH_IN(sk), SLH_IN(plan), uint32_t tree,
                     uint32_t part, SLH_OUT(row));
bool slhdsa_xmss_job(uint8_t set, uint8_t phase, SLH_IN(sk), SLH_IN(plan),
                     uint32_t layer, uint32_t part, SLH_IN(wots_input), SLH_OUT(row));
bool slhdsa_fors_tree_job(uint8_t set, SLH_IN(sk), SLH_IN(plan), uint32_t tree,
                          uint32_t part, bool twin, SLH_OUT(root), SLH_OUT(payload));
bool slhdsa_xmss_tree_job(uint8_t set, SLH_IN(sk), SLH_IN(plan), uint32_t layer,
                          uint32_t part, bool twin, SLH_OUT(root), SLH_OUT(payload));
bool slhdsa_packed_tree(uint8_t set, bool fors, uint32_t height, uint32_t index,
                        uint32_t part, bool twin, bool prefer_x4, SLH_IN(sk), SLH_IN(plan),
                        SLH_OUT(root), SLH_OUT(path));
bool slhdsa_reduce_fors_tree(uint8_t set, uint32_t tree, SLH_IN(sk), SLH_IN(plan), SLH_IN(rows),
                             SLH_OUT(pair), SLH_OUT(path));
bool slhdsa_reduce_slot(uint8_t set, uint32_t slot, uint32_t height, SLH_IN(sk), SLH_IN(plan),
                        SLH_IN(rows), SLH_IN(cache), SLH_OUT(root), SLH_OUT(stage));
bool slhdsa_verify_prepare(uint8_t set, bool hedged, SLH_IN(sk), SLH_IN(msg),
                           SLH_IN(ctx), SLH_IN(addrnd), SLH_IN(plan), SLH_IN(stage),
                           uint8_t *digest);
bool slhdsa_verify_slot(uint8_t set, uint32_t slot, SLH_IN(sk), const uint8_t *digest,
                        SLH_IN(stage), SLH_IN(inputs), uint8_t *diff);
bool slhdsa_release(uint8_t set, SLH_IN(diffs), SLH_IN(stage), SLH_OUT(sig));
bool slhdsa_cache_build_job(uint8_t set, uint8_t layers, uint8_t phase, SLH_IN(sk),
                            uint32_t entry, SLH_IN(link_nodes), SLH_OUT(row));
bool slhdsa_join_hardened(uint8_t set, uint8_t phase, bool hedged, SLH_IN(sk),
                          SLH_IN(msg), SLH_IN(ctx), SLH_IN(addrnd), SLH_IN(plan),
                          SLH_IN(fors_rows), SLH_IN(xmss_rows), SLH_IN(cache),
                          SLH_OUT(inputs), SLH_OUT(stage), SLH_OUT(sig));
#undef SLH_IN
#undef SLH_OUT

typedef void SlhKeygen(uint8_t *pk, uint8_t *sk, const uint8_t *sk_seed,
                       const uint8_t *sk_prf, const uint8_t *pk_seed);
#define SLH_KEYGEN_PAIR(shape)                          \
  extern SlhKeygen pq_slhdsa_sha2_##shape##_keygen_internal; \
  extern SlhKeygen pq_slhdsa_shake_##shape##_keygen_internal
SLH_KEYGEN_PAIR(128s);
SLH_KEYGEN_PAIR(128f);
SLH_KEYGEN_PAIR(192s);
SLH_KEYGEN_PAIR(192f);
SLH_KEYGEN_PAIR(256s);
SLH_KEYGEN_PAIR(256f);
#undef SLH_KEYGEN_PAIR

/* Optional wall-clock hooks for the instrumented benchmark only. */
#ifdef CLEVER_SLHDSA_BENCH_PROFILE
enum SlhBenchEvent { SLH_CACHE_BEGIN, SLH_CACHE_END, SLH_PREPARE_BEGIN, SLH_TREES_BEGIN,
                     SLH_RELEASE_BEGIN, SLH_RELEASE_END,
                     SLH_CLEANUP_END, SLH_EVENT_COUNT };
enum SlhBenchJob { SLH_FORS, SLH_XMSS, SLH_WOTS, SLH_VERIFY };
void slh_bench_mark(enum SlhBenchEvent event);
void slh_bench_worker(void);
void slh_bench_job(enum SlhBenchJob kind, unsigned id, bool begin);
#define SLH_MARK(event) slh_bench_mark(event)
#else
#define SLH_MARK(event) ((void)0)
#endif
#endif
