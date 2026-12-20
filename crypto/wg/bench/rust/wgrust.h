#pragma once
#include <stdint.h>
typedef struct Bt Bt;
void bt_public(uint8_t *out, const uint8_t *sk);
Bt *bt_new(const uint8_t *sk, const uint8_t *peer, const uint8_t *psk, uint32_t index, uint64_t limit);
void bt_free(Bt *);
// kind: 0 done, 1 to the network, 4 / 6 to the tunnel, -1 an error
int32_t bt_initiate(Bt *, uint8_t *out, uint64_t cap, uint64_t *n);
int32_t bt_encap(Bt *, const uint8_t *src, uint64_t len, uint8_t *out, uint64_t cap, uint64_t *n);
int32_t bt_decap(Bt *, const uint8_t *pkt, uint64_t len, uint8_t *out, uint64_t cap, uint64_t *n);
void bt_replay_verdicts(const uint64_t *c, uint64_t n, uint8_t *out);
void bt_replay_fresh_then_accept(const uint64_t *c, uint64_t n, uint8_t *out);
uint64_t bt_bench_replay(const uint64_t *c, uint64_t n, uint64_t reps);
uint64_t bt_bench_handshake(uint64_t n, uint32_t stage);
uint64_t bt_bench_transport(uint64_t size, uint64_t n, uint32_t what);
uint64_t bt_bench_mac(uint64_t n, uint32_t what);
