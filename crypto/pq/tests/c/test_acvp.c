/*
 * test_acvp.c — Byte-for-byte compliance test against all 640 official NIST ACVP
 * FIPS 203 (ML-KEM-768, ML-KEM-1024) and FIPS 204 (ML-DSA-44, ML-DSA-65, ML-DSA-87)
 * test vectors in tests/vectors/.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "clever_pq.h"

#define MAX_HEX_BYTES 32768

typedef struct {
  char key[64];
  char *val;
} KV;

typedef struct {
  KV items[16];
  int count;
} Stanza;

static void stanza_free(Stanza *s) {
  for (int i = 0; i < s->count; i++) free(s->items[i].val);
  s->count = 0;
}

static const char *stanza_get(const Stanza *s, const char *k) {
  for (int i = 0; i < s->count; i++) {
    if (strcmp(s->items[i].key, k) == 0) return s->items[i].val;
  }
  return NULL;
}

static int hex_val(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static size_t decode_hex(const char *hex, uint8_t *out, size_t max_out) {
  if (!hex) return 0;
  size_t len = strlen(hex);
  if (len % 2 != 0 || len / 2 > max_out) {
    fprintf(stderr, "invalid hex length %zu (max %zu)\n", len, max_out * 2);
    exit(2);
  }
  for (size_t i = 0; i < len / 2; i++) {
    int hi = hex_val(hex[2 * i]), lo = hex_val(hex[2 * i + 1]);
    if (hi < 0 || lo < 0) {
      fprintf(stderr, "invalid hex char\n");
      exit(2);
    }
    out[i] = (uint8_t)((hi << 4) | lo);
  }
  return len / 2;
}

static int next_stanza(FILE *fp, Stanza *s) {
  stanza_free(s);
  char *line = NULL;
  size_t cap = 0;
  ssize_t n;
  while ((n = getline(&line, &cap, fp)) != -1) {
    while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = '\0';
    if (n == 0) {
      if (s->count > 0) { free(line); return 1; }
      continue;
    }
    if (line[0] == '#') continue;
    char *eq = strchr(line, '=');
    if (!eq) continue;
    *eq = '\0';
    if (s->count < 16) {
      strncpy(s->items[s->count].key, line, 63);
      s->items[s->count].key[63] = '\0';
      s->items[s->count].val = strdup(eq + 1);
      s->count++;
    }
  }
  free(line);
  return s->count > 0 ? 1 : 0;
}

static int total_pass = 0;
static int total_fail = 0;

static void check_bytes(const char *name, const char *tc, const uint8_t *got, const uint8_t *exp, size_t n) {
  if (memcmp(got, exp, n) == 0) {
    total_pass++;
  } else {
    total_fail++;
    fprintf(stderr, "FAIL %s tc=%s (first diff:", name, tc ? tc : "?");
    for (size_t i = 0; i < n; i++) {
      if (got[i] != exp[i]) {
        fprintf(stderr, " @%zu got=%02x exp=%02x)\n", i, got[i], exp[i]);
        break;
      }
    }
  }
}

static void check_bool(const char *name, const char *tc, bool got, bool exp) {
  if (got == exp) {
    total_pass++;
  } else {
    total_fail++;
    fprintf(stderr, "FAIL %s tc=%s got=%d exp=%d\n", name, tc ? tc : "?", (int)got, (int)exp);
  }
}

static void run_mlkem_keygen(const char *path, int is1024) {
  FILE *fp = fopen(path, "r");
  if (!fp) { perror(path); exit(2); }
  Stanza s = {0};
  int cnt = 0;
  uint8_t d[32], z[32], ek[1568], dk[3168], exp_ek[1568], exp_dk[3168];
  while (next_stanza(fp, &s)) {
    const char *tc = stanza_get(&s, "tcId");
    decode_hex(stanza_get(&s, "d"), d, 32);
    decode_hex(stanza_get(&s, "z"), z, 32);
    size_t ek_len = is1024 ? 1568 : 1184;
    size_t dk_len = is1024 ? 3168 : 2400;
    decode_hex(stanza_get(&s, "ek"), exp_ek, ek_len);
    decode_hex(stanza_get(&s, "dk"), exp_dk, dk_len);
    if (is1024) pq_mlkem1024_keygen_internal(ek, dk, d, z);
    else pq_mlkem768_keygen_internal(ek, dk, d, z);
    check_bytes(is1024 ? "ML-KEM-1024 keyGen ek" : "ML-KEM-768 keyGen ek", tc, ek, exp_ek, ek_len);
    check_bytes(is1024 ? "ML-KEM-1024 keyGen dk" : "ML-KEM-768 keyGen dk", tc, dk, exp_dk, dk_len);
    cnt++;
  }
  stanza_free(&s);
  fclose(fp);
  printf("  %s: %d cases\n", path, cnt);
}

static void run_mlkem_encapdecap(const char *path, int is1024) {
  FILE *fp = fopen(path, "r");
  if (!fp) { perror(path); exit(2); }
  Stanza s = {0};
  int cnt = 0;
  uint8_t ek[1568], dk[3168], ct[1568], exp_ct[1568], m[32], ss[32], exp_ss[32];
  size_t ek_len = is1024 ? 1568 : 1184;
  size_t dk_len = is1024 ? 3168 : 2400;
  size_t ct_len = is1024 ? 1568 : 1088;
  while (next_stanza(fp, &s)) {
    const char *tc = stanza_get(&s, "tcId");
    const char *fn = stanza_get(&s, "function");
    if (strcmp(fn, "encapsulation") == 0) {
      decode_hex(stanza_get(&s, "ek"), ek, ek_len);
      decode_hex(stanza_get(&s, "m"), m, 32);
      decode_hex(stanza_get(&s, "c"), exp_ct, ct_len);
      decode_hex(stanza_get(&s, "k"), exp_ss, 32);
      if (is1024) pq_mlkem1024_encaps_internal(ct, ss, ek, m);
      else pq_mlkem768_encaps_internal(ct, ss, ek, m);
      check_bytes(is1024 ? "ML-KEM-1024 encaps ct" : "ML-KEM-768 encaps ct", tc, ct, exp_ct, ct_len);
      check_bytes(is1024 ? "ML-KEM-1024 encaps ss" : "ML-KEM-768 encaps ss", tc, ss, exp_ss, 32);
    } else if (strcmp(fn, "decapsulation") == 0) {
      decode_hex(stanza_get(&s, "dk"), dk, dk_len);
      decode_hex(stanza_get(&s, "c"), ct, ct_len);
      decode_hex(stanza_get(&s, "k"), exp_ss, 32);
      if (is1024) pq_mlkem1024_decaps(ss, dk, ct);
      else pq_mlkem768_decaps(ss, dk, ct);
      check_bytes(is1024 ? "ML-KEM-1024 decaps ss" : "ML-KEM-768 decaps ss", tc, ss, exp_ss, 32);
    } else if (strcmp(fn, "encapsulationKeyCheck") == 0) {
      decode_hex(stanza_get(&s, "ek"), ek, ek_len);
      bool exp = strcmp(stanza_get(&s, "testPassed"), "1") == 0;
      bool got = is1024 ? pq_mlkem1024_check_ek(ek) : pq_mlkem768_check_ek(ek);
      check_bool(is1024 ? "ML-KEM-1024 checkEk" : "ML-KEM-768 checkEk", tc, got, exp);
    } else if (strcmp(fn, "decapsulationKeyCheck") == 0) {
      decode_hex(stanza_get(&s, "dk"), dk, dk_len);
      bool exp = strcmp(stanza_get(&s, "testPassed"), "1") == 0;
      bool got = is1024 ? pq_mlkem1024_check_dk(dk) : pq_mlkem768_check_dk(dk);
      check_bool(is1024 ? "ML-KEM-1024 checkDk" : "ML-KEM-768 checkDk", tc, got, exp);
    }
    cnt++;
  }
  stanza_free(&s);
  fclose(fp);
  printf("  %s: %d cases\n", path, cnt);
}

static void run_mldsa_keygen(const char *path, int level) {
  FILE *fp = fopen(path, "r");
  if (!fp) { perror(path); exit(2); }
  Stanza s = {0};
  int cnt = 0;
  uint8_t seed[32], pk[2592], sk[4896], exp_pk[2592], exp_sk[4896];
  size_t pk_len = level == 44 ? 1312 : (level == 65 ? 1952 : 2592);
  size_t sk_len = level == 44 ? 2560 : (level == 65 ? 4032 : 4896);
  while (next_stanza(fp, &s)) {
    const char *tc = stanza_get(&s, "tcId");
    decode_hex(stanza_get(&s, "seed"), seed, 32);
    decode_hex(stanza_get(&s, "pk"), exp_pk, pk_len);
    decode_hex(stanza_get(&s, "sk"), exp_sk, sk_len);
    if (level == 44) pq_mldsa44_keygen_internal(pk, sk, seed);
    else if (level == 65) pq_mldsa65_keygen_internal(pk, sk, seed);
    else pq_mldsa87_keygen_internal(pk, sk, seed);
    char lbl[64];
    snprintf(lbl, sizeof lbl, "ML-DSA-%d keyGen pk", level);
    check_bytes(lbl, tc, pk, exp_pk, pk_len);
    snprintf(lbl, sizeof lbl, "ML-DSA-%d keyGen sk", level);
    check_bytes(lbl, tc, sk, exp_sk, sk_len);
    cnt++;
  }
  stanza_free(&s);
  fclose(fp);
  printf("  %s: %d cases\n", path, cnt);
}

static void run_mldsa_siggen(const char *path, int level) {
  FILE *fp = fopen(path, "r");
  if (!fp) { perror(path); exit(2); }
  Stanza s = {0};
  int cnt = 0;
  uint8_t sk[4896], rnd[32], sig[4627], exp_sig[4627], mu[64], ctx[256];
  uint8_t *msg = malloc(MAX_HEX_BYTES);
  size_t sk_len = level == 44 ? 2560 : (level == 65 ? 4032 : 4896);
  size_t sig_len = level == 44 ? 2420 : (level == 65 ? 3309 : 4627);
  while (next_stanza(fp, &s)) {
    const char *tc = stanza_get(&s, "tcId");
    const char *iface = stanza_get(&s, "interface");
    int ext_mu = strcmp(stanza_get(&s, "externalMu"), "1") == 0;
    decode_hex(stanza_get(&s, "sk"), sk, sk_len);
    decode_hex(stanza_get(&s, "rnd"), rnd, 32);
    decode_hex(stanza_get(&s, "signature"), exp_sig, sig_len);
    bool ok = false;
    if (ext_mu) {
      decode_hex(stanza_get(&s, "mu"), mu, 64);
      if (level == 44) ok = pq_mldsa44_sign_mu(sig, sk, mu, rnd);
      else if (level == 65) ok = pq_mldsa65_sign_mu(sig, sk, mu, rnd);
      else ok = pq_mldsa87_sign_mu(sig, sk, mu, rnd);
    } else if (strcmp(iface, "external") == 0) {
      size_t msg_len = decode_hex(stanza_get(&s, "message"), msg, MAX_HEX_BYTES);
      size_t ctx_len = decode_hex(stanza_get(&s, "context"), ctx, 256);
      if (level == 44) ok = pq_mldsa44_sign(sig, sk, msg, msg_len, ctx, ctx_len, rnd);
      else if (level == 65) ok = pq_mldsa65_sign(sig, sk, msg, msg_len, ctx, ctx_len, rnd);
      else ok = pq_mldsa87_sign(sig, sk, msg, msg_len, ctx, ctx_len, rnd);
    } else {
      size_t msg_len = decode_hex(stanza_get(&s, "message"), msg, MAX_HEX_BYTES);
      if (level == 44) ok = pq_mldsa44_sign_internal(sig, sk, msg, msg_len, rnd);
      else if (level == 65) ok = pq_mldsa65_sign_internal(sig, sk, msg, msg_len, rnd);
      else ok = pq_mldsa87_sign_internal(sig, sk, msg, msg_len, rnd);
    }
    char lbl[64];
    snprintf(lbl, sizeof lbl, "ML-DSA-%d sigGen ok", level);
    check_bool(lbl, tc, ok, true);
    snprintf(lbl, sizeof lbl, "ML-DSA-%d sigGen sig", level);
    check_bytes(lbl, tc, sig, exp_sig, sig_len);
    cnt++;
  }
  free(msg);
  stanza_free(&s);
  fclose(fp);
  printf("  %s: %d cases\n", path, cnt);
}

static void run_mldsa_sigver(const char *path, int level) {
  FILE *fp = fopen(path, "r");
  if (!fp) { perror(path); exit(2); }
  Stanza s = {0};
  int cnt = 0;
  uint8_t pk[2592], sig[4627], mu[64], ctx[256];
  uint8_t *msg = malloc(MAX_HEX_BYTES);
  size_t pk_len = level == 44 ? 1312 : (level == 65 ? 1952 : 2592);
  size_t sig_len = level == 44 ? 2420 : (level == 65 ? 3309 : 4627);
  while (next_stanza(fp, &s)) {
    const char *tc = stanza_get(&s, "tcId");
    const char *iface = stanza_get(&s, "interface");
    int ext_mu = strcmp(stanza_get(&s, "externalMu"), "1") == 0;
    bool exp = strcmp(stanza_get(&s, "testPassed"), "1") == 0;
    decode_hex(stanza_get(&s, "pk"), pk, pk_len);
    decode_hex(stanza_get(&s, "signature"), sig, sig_len);
    bool got = false;
    if (ext_mu) {
      decode_hex(stanza_get(&s, "mu"), mu, 64);
      if (level == 44) got = pq_mldsa44_verify_mu(pk, mu, sig);
      else if (level == 65) got = pq_mldsa65_verify_mu(pk, mu, sig);
      else got = pq_mldsa87_verify_mu(pk, mu, sig);
    } else if (strcmp(iface, "external") == 0) {
      size_t msg_len = decode_hex(stanza_get(&s, "message"), msg, MAX_HEX_BYTES);
      size_t ctx_len = decode_hex(stanza_get(&s, "context"), ctx, 256);
      if (level == 44) got = pq_mldsa44_verify(pk, msg, msg_len, ctx, ctx_len, sig);
      else if (level == 65) got = pq_mldsa65_verify(pk, msg, msg_len, ctx, ctx_len, sig);
      else got = pq_mldsa87_verify(pk, msg, msg_len, ctx, ctx_len, sig);
    } else {
      size_t msg_len = decode_hex(stanza_get(&s, "message"), msg, MAX_HEX_BYTES);
      if (level == 44) got = pq_mldsa44_verify_internal(pk, msg, msg_len, sig);
      else if (level == 65) got = pq_mldsa65_verify_internal(pk, msg, msg_len, sig);
      else got = pq_mldsa87_verify_internal(pk, msg, msg_len, sig);
    }
    char lbl[64];
    snprintf(lbl, sizeof lbl, "ML-DSA-%d sigVer", level);
    check_bool(lbl, tc, got, exp);
    cnt++;
  }
  free(msg);
  stanza_free(&s);
  fclose(fp);
  printf("  %s: %d cases\n", path, cnt);
}

int main(void) {
  printf("Running NIST ACVP FIPS 203 & FIPS 204 test suite...\n");
  run_mlkem_keygen("tests/vectors/mlkem768_keygen.vec", 0);
  run_mlkem_encapdecap("tests/vectors/mlkem768_encapdecap.vec", 0);
  run_mlkem_keygen("tests/vectors/mlkem1024_keygen.vec", 1);
  run_mlkem_encapdecap("tests/vectors/mlkem1024_encapdecap.vec", 1);
  run_mldsa_keygen("tests/vectors/mldsa44_keygen.vec", 44);
  run_mldsa_siggen("tests/vectors/mldsa44_siggen.vec", 44);
  run_mldsa_sigver("tests/vectors/mldsa44_sigver.vec", 44);
  run_mldsa_keygen("tests/vectors/mldsa65_keygen.vec", 65);
  run_mldsa_siggen("tests/vectors/mldsa65_siggen.vec", 65);
  run_mldsa_sigver("tests/vectors/mldsa65_sigver.vec", 65);
  run_mldsa_keygen("tests/vectors/mldsa87_keygen.vec", 87);
  run_mldsa_siggen("tests/vectors/mldsa87_siggen.vec", 87);
  run_mldsa_sigver("tests/vectors/mldsa87_sigver.vec", 87);
  printf("ACVP SUMMARY: %d assertions passed, %d failed\n", total_pass, total_fail);
  return total_fail == 0 ? 0 : 1;
}
