/* Instantiate the same timed callbacks for each Clever build. */

static double BENCH_CALLBACK(kem_keygen)(void *v, int iters) {
  KemCtx *c = v;
  uint8_t ek[1568], dk[3168];
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    c->d[0] = (uint8_t)i;
    if (c->is1024) BENCH_EXPORT(pq_mlkem1024_keygen_internal)(ek, dk, c->d, c->z);
    else BENCH_EXPORT(pq_mlkem768_keygen_internal)(ek, dk, c->d, c->z);
  }
  uint64_t dt = now_ns() - t0;
  c->ss[0] ^= ek[0] ^ dk[0];
  return (double)dt / (double)iters / 1000.0;
}

static double BENCH_CALLBACK(kem_encaps)(void *v, int iters) {
  KemCtx *c = v;
  uint8_t ct[1568], ss[32];
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    c->m[0] = (uint8_t)i;
    if (c->is1024) BENCH_EXPORT(pq_mlkem1024_encaps_internal)(ct, ss, c->ek, c->m);
    else BENCH_EXPORT(pq_mlkem768_encaps_internal)(ct, ss, c->ek, c->m);
  }
  uint64_t dt = now_ns() - t0;
  c->ss[0] ^= ct[0] ^ ss[0];
  return (double)dt / (double)iters / 1000.0;
}

static double BENCH_CALLBACK(kem_decaps)(void *v, int iters) {
  KemCtx *c = v;
  uint8_t ss[32];
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    if (c->is1024) BENCH_EXPORT(pq_mlkem1024_decaps)(ss, c->dk, c->ct);
    else BENCH_EXPORT(pq_mlkem768_decaps)(ss, c->dk, c->ct);
  }
  uint64_t dt = now_ns() - t0;
  c->ss[0] ^= ss[0];
  return (double)dt / (double)iters / 1000.0;
}

static double BENCH_CALLBACK(dsa_keygen)(void *v, int iters) {
  DsaCtx *c = v;
  uint8_t pk[2592], sk[4896];
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    c->seed[0] = (uint8_t)i;
    if (c->level == 44) BENCH_EXPORT(pq_mldsa44_keygen_internal)(pk, sk, c->seed);
    else if (c->level == 65) BENCH_EXPORT(pq_mldsa65_keygen_internal)(pk, sk, c->seed);
    else BENCH_EXPORT(pq_mldsa87_keygen_internal)(pk, sk, c->seed);
  }
  uint64_t dt = now_ns() - t0;
  c->sink ^= pk[0] ^ sk[0];
  return (double)dt / (double)iters / 1000.0;
}

static double BENCH_CALLBACK(dsa_sign)(void *v, int iters) {
  DsaCtx *c = v;
  uint8_t sig[4627];
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    const uint8_t *m = c->msgs[i % N_MSGS];
    if (c->level == 44) BENCH_EXPORT(pq_mldsa44_sign)(sig, c->sk, m, 64, NULL, 0, c->zero_rnd);
    else if (c->level == 65) BENCH_EXPORT(pq_mldsa65_sign)(sig, c->sk, m, 64, NULL, 0, c->zero_rnd);
    else BENCH_EXPORT(pq_mldsa87_sign)(sig, c->sk, m, 64, NULL, 0, c->zero_rnd);
  }
  uint64_t dt = now_ns() - t0;
  c->sink ^= sig[0];
  return (double)dt / (double)iters / 1000.0;
}

static double BENCH_CALLBACK(dsa_verify)(void *v, int iters) {
  DsaCtx *c = v;
  int acc = 0;
  uint64_t t0 = now_ns();
  for (int i = 0; i < iters; i++) {
    int j = i % N_MSGS;
    bool ok;
    if (c->level == 44) ok = BENCH_EXPORT(pq_mldsa44_verify)(c->pk, c->msgs[j], 64, NULL, 0, c->sigs[j]);
    else if (c->level == 65) ok = BENCH_EXPORT(pq_mldsa65_verify)(c->pk, c->msgs[j], 64, NULL, 0, c->sigs[j]);
    else ok = BENCH_EXPORT(pq_mldsa87_verify)(c->pk, c->msgs[j], 64, NULL, 0, c->sigs[j]);
    acc += ok;
  }
  uint64_t dt = now_ns() - t0;
  if (acc != iters) abort();
  return (double)dt / (double)iters / 1000.0;
}
