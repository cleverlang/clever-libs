// The published vectors of tests/vectors/vectors.txt through the exports.
//   vectors FILE [-full]     (-full: the million X25519 iterations of RFC 7748)
#include "clever_wg.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, total;
static void check(const char *what, int line, bool ok) {
  total++;
  if (!ok) { fails++; printf("FAIL %s (line %d)\n", what, line); }
}
static uint8_t *unhex(const char *s, size_t *n) {
  if (!strcmp(s, "-")) s = "";
  *n = strlen(s) / 2;
  uint8_t *b = malloc(*n + 1);
  for (size_t i = 0; i < *n; i++) { unsigned v; sscanf(s + 2 * i, "%2x", &v); b[i] = (uint8_t)v; }
  return b;
}
static bool eq(const void *a, const void *b, size_t n) { return n == 0 || memcmp(a, b, n) == 0; }

static void selftest_seq(uint8_t *out, size_t len, uint32_t seed) {   // RFC 7693 appendix E
  uint32_t a = 0xDEAD4BADu * seed, b = 1;
  for (size_t i = 0; i < len; i++) { uint32_t t = a + b; a = b; b = t; out[i] = (t >> 24) & 0xFF; }
}

int main(int argc, char **argv) {
  bool full = argc > 2 && !strcmp(argv[2], "-full");
  FILE *f = fopen(argv[1], "r");
  if (!f) return 2;
  static char line[1 << 20];
  int ln = 0;
  while (fgets(line, sizeof line, f)) {
    ln++;
    char *w[8]; int nw = 0;
    for (char *t = strtok(line, " \n"); t && nw < 8; t = strtok(NULL, " \n")) w[nw++] = t;
    if (!nw || w[0][0] == '#') continue;
    uint8_t *b[8]; size_t n[8];
    for (int i = 1; i < nw; i++) b[i] = unhex(w[i], &n[i]);
    uint8_t out[32], out2[32], out3[32];
    if (!strcmp(w[0], "x25519")) {
      wg_x25519(out, b[1], b[2]);
      check("x25519", ln, eq(out, b[3], 32));
    } else if (!strcmp(w[0], "x25519base")) {
      wg_public_key(out, b[1]);
      check("public key (comb)", ln, eq(out, b[2], 32));
      uint8_t nine[32] = {9};
      wg_x25519(out, b[1], nine);
      check("public key (ladder)", ln, eq(out, b[2], 32));
    } else if (!strcmp(w[0], "x25519iter")) {
      long it = atol(w[1]);
      if (it > 1000 && !full) { printf("skip x25519iter %ld (use -full)\n", it); continue; }
      uint8_t k[32] = {9}, u[32] = {9}, r[32];
      for (long i = 0; i < it; i++) { wg_x25519(r, k, u); memcpy(u, k, 32); memcpy(k, r, 32); }
      check("x25519 iterated", ln, eq(k, b[2], 32));
    } else if (!strcmp(w[0], "lowpoint")) {
      uint8_t k[32] = {1, 2, 3, 4, 5, 6, 7}, z[32] = {0};
      wg_x25519(out, k, b[1]);
      check("low-order point gives zeros", ln, eq(out, z, 32));
      uint64_t st[256]; uint8_t ks[704], psk[32] = {0};
      check("low-order peer key refused", ln, wg_init(st, ks, k, b[1], psk) == 0xFFFFFFFFFFFFFF06ull);
    } else if (!strcmp(w[0], "blake2s")) {
      uint64_t nn = strtoul(w[1], NULL, 16);
      check("blake2s call", ln, wg_blake2s(out, nn, b[2], n[2], b[3], n[3]));
      check("blake2s", ln, n[4] == nn && eq(out, b[4], nn));
    } else if (!strcmp(w[0], "blake2sgrand")) {
      static const size_t md_len[4] = {16, 20, 28, 32}, in_len[6] = {0, 3, 64, 65, 255, 1024};
      uint8_t all[2 * 6 * (16 + 20 + 28 + 32)], in[1024], key[32]; size_t at = 0;
      for (int i = 0; i < 4; i++) for (int j = 0; j < 6; j++) {
        selftest_seq(in, in_len[j], (uint32_t)in_len[j]);
        wg_blake2s(out, md_len[i], key, 0, in, in_len[j]);
        memcpy(all + at, out, md_len[i]); at += md_len[i];
        selftest_seq(key, md_len[i], (uint32_t)md_len[i]);
        wg_blake2s(out, md_len[i], key, md_len[i], in, in_len[j]);
        memcpy(all + at, out, md_len[i]); at += md_len[i];
      }
      wg_blake2s(out, 32, key, 0, all, at);
      check("blake2s RFC 7693 appendix E self-test (48 digests)", ln, eq(out, b[1], 32));
    } else if (!strcmp(w[0], "poly1305")) {
      wg_poly1305(out, b[1], b[2], n[2]);
      check("poly1305", ln, n[1] == 32 && eq(out, b[3], 16));
    } else if (!strcmp(w[0], "hchacha")) {
      wg_hchacha20(out, b[1], b[2]);
      check("hchacha20", ln, eq(out, b[3], 32));
    } else if (!strcmp(w[0], "kdf")) {
      uint8_t k[32] = {0}; memcpy(k, b[1], n[1]);
      wg_kdf(out, out2, out3, 3, k, b[2], n[2]);
      check("KDF3", ln, eq(out, b[3], 32) && eq(out2, b[4], 32) && eq(out3, b[5], 32));
      memset(out, 0, 32); memset(out2, 0, 32);
      wg_kdf(out, out2, out3, 2, k, b[2], n[2]);
      check("KDF2", ln, eq(out, b[3], 32) && eq(out2, b[4], 32));
      memset(out, 0, 32);
      wg_kdf(out, out2, out3, 1, k, b[2], n[2]);
      check("KDF1", ln, eq(out, b[3], 32));
    } else if (!strcmp(w[0], "aead") || !strcmp(w[0], "xaead")) {
      bool x = w[0][0] == 'x';
      size_t m = n[4];
      uint8_t *ct = malloc(m + 1), *pt = malloc(m + 1), tag[16];
      check("sizes", ln, n[5] == m + 16 && n[1] == 32 && n[2] == (x ? 24 : 12));
      bool ok = x ? wg_xaead_seal(ct, m, tag, b[1], b[2], b[3], n[3], b[4], m)
                  : wg_aead_seal(ct, m, tag, b[1], b[2], b[3], n[3], b[4], m);
      check("aead seal", ln, ok && eq(ct, b[5], m) && eq(tag, b[5] + m, 16));
      ok = x ? wg_xaead_open(pt, m, b[5] + m, b[1], b[2], b[3], n[3], b[5], m)
             : wg_aead_open(pt, m, b[5] + m, b[1], b[2], b[3], n[3], b[5], m);
      check("aead open", ln, ok && eq(pt, b[4], m));
      for (int bit = 0; bit < 128; bit += 37) {      // a tampered tag: refused, output cleared
        memcpy(tag, b[5] + m, 16); tag[bit / 8] ^= 1 << (bit % 8);
        ok = x ? wg_xaead_open(pt, m, tag, b[1], b[2], b[3], n[3], b[5], m)
               : wg_aead_open(pt, m, tag, b[1], b[2], b[3], n[3], b[5], m);
        bool zero = true; for (size_t i = 0; i < m; i++) zero &= pt[i] == 0;
        check("tampered tag", ln, !ok && zero);
      }
      free(ct); free(pt);
    } else { printf("unknown kind %s\n", w[0]); fails++; }
    for (int i = 1; i < nw; i++) free(b[i]);
  }
  // the handshake's constants (whitepaper section 5.4.1)
  {
    const char *c = "Noise_IKpsk2_25519_ChaChaPoly_BLAKE2s", *id = "WireGuard v1 zx2c4 Jason@zx2c4.com";
    uint8_t ck[32], buf[128], h[32], none[1];
    wg_blake2s(ck, 32, none, 0, (const uint8_t *)c, strlen(c));
    memcpy(buf, ck, 32); memcpy(buf + 32, id, strlen(id));
    wg_blake2s(h, 32, none, 0, buf, 32 + strlen(id));
    FILE *s = fopen("src/noise.clvr", "r");
    static char src[1 << 18]; size_t k = s ? fread(src, 1, sizeof src - 1, s) : 0; src[k] = 0;
    for (int which = 0; which < 2; which++) {
      char *p = strstr(src, which ? "INIT_HASH: Array<U8, 32> = [" : "INIT_CK: Array<U8, 32> = [");
      bool ok = p != NULL;
      if (ok) { p = strchr(p, '=') + 1; for (int i = 0; i < 32; i++) { while (*p < '0' || *p > '9') p++; ok &= strtoul(p, &p, 10) == (which ? h : ck)[i]; p += 2; } }
      check("construction and identifier hashes in src/noise.clvr", which, ok);
    }
  }
  printf("vectors: %d checks, %d failed\n", total, fails);
  return fails != 0;
}
