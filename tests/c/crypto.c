/* clever-x509's signature verification against OpenSSL's libcrypto on random inputs:
 * for each key type and size, random messages signed by OpenSSL must verify
 * (x509_sig_verify == 0), and with one random bit of the signature or the message
 * flipped must not. RSA 2048, 3072, 4096 and 8192 bits, PKCS#1 v1.5 and PSS (salt =
 * hash length), SHA-256/384/512; ECDSA P-256 and P-384 with SHA-256/384/512; Ed25519.
 *     crypto [-n ROUNDS] */
#include <openssl/evp.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "x509.h"

static uint64_t rs = 0x9E3779B97F4A7C15ull;
static uint64_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }

static const char *const PKCS1[3] = {"06092a864886f70d01010b0500", "06092a864886f70d01010c0500", "06092a864886f70d01010d0500"};
static size_t unhex(const char *s, uint8_t *o) { size_t n = strlen(s) / 2; for (size_t i = 0; i < n; i++) { unsigned v; sscanf(s + 2 * i, "%2x", &v); o[i] = (uint8_t)v; } return n; }
static size_t pss_alg(int h, uint8_t *o) {   /* h: 1 SHA-256, 2 SHA-384, 3 SHA-512 */
    char s[200];
    snprintf(s, sizeof s, "06092a864886f70d01010a3034a00f300d060960864801650304020%d0500a11c301a06092a864886f70d010108300d060960864801650304020%d0500a2030201%02x", h, h, 16 * (h + 1));
    return unhex(s, o);
}

static long fails, checks;
static void expect(const char *what, uint64_t got, int ok) {
    checks++;
    if ((got == 0) != ok) { fails++; if (fails < 20) printf("FAIL %s: x509_sig_verify = %llu, expected %s\n", what, (unsigned long long)got, ok ? "valid" : "invalid"); }
}

static void one(const char *what, EVP_PKEY *k, const EVP_MD *md, int pss, const uint8_t *alg, size_t al) {
    uint8_t spki[4096], *p = spki;
    int sl = i2d_PUBKEY(k, &p);
    uint8_t msg[300]; size_t ml = rnd() % sizeof msg;
    for (size_t i = 0; i < ml; i++) msg[i] = (uint8_t)rnd();
    uint8_t sig[1100]; size_t sgl = sizeof sig;
    EVP_MD_CTX *mc = EVP_MD_CTX_new(); EVP_PKEY_CTX *pc = NULL;
    EVP_DigestSignInit(mc, &pc, md, NULL, k);
    if (pss) { EVP_PKEY_CTX_set_rsa_padding(pc, RSA_PKCS1_PSS_PADDING); EVP_PKEY_CTX_set_rsa_pss_saltlen(pc, RSA_PSS_SALTLEN_DIGEST); }
    if (EVP_DigestSign(mc, sig, &sgl, msg, ml) != 1) { printf("sign failed: %s\n", what); exit(2); }
    EVP_MD_CTX_free(mc);
    expect(what, x509_sig_verify(spki, (uint64_t)sl, alg, al, sig, sgl, msg, ml), 1);
    uint8_t bad[1100]; memcpy(bad, sig, sgl); bad[rnd() % sgl] ^= (uint8_t)(1u << (rnd() % 8));
    expect(what, x509_sig_verify(spki, (uint64_t)sl, alg, al, bad, sgl, msg, ml), 0);
    if (ml) { msg[rnd() % ml] ^= 1; expect(what, x509_sig_verify(spki, (uint64_t)sl, alg, al, sig, sgl, msg, ml), 0); }
}

int main(int argc, char **argv) {
    int rounds = argc > 2 ? atoi(argv[2]) : 1;
    const EVP_MD *mds[3] = {EVP_sha256(), EVP_sha384(), EVP_sha512()};
    uint8_t alg[128]; size_t al;
    for (int r = 0; r < rounds; r++) {
        static const int bits[4] = {2048, 3072, 4096, 8192};
        for (int b = 0; b < 4; b++) {
            EVP_PKEY *k = EVP_PKEY_Q_keygen(NULL, NULL, "RSA", (size_t)bits[b]);
            for (int h = 0; h < 3; h++) {
                char w[64];
                for (int i = 0; i < 4; i++) {
                    snprintf(w, sizeof w, "RSA-%d PKCS#1 SHA-%d", bits[b], h == 0 ? 256 : h == 1 ? 384 : 512);
                    al = unhex(PKCS1[h], alg); one(w, k, mds[h], 0, alg, al);
                    snprintf(w, sizeof w, "RSA-%d PSS SHA-%d", bits[b], h == 0 ? 256 : h == 1 ? 384 : 512);
                    al = pss_alg(h + 1, alg); one(w, k, mds[h], 1, alg, al);
                }
            }
            EVP_PKEY_free(k);
        }
        for (int i = 0; i < 50; i++) {
            EVP_PKEY *k = EVP_PKEY_Q_keygen(NULL, NULL, "EC", "P-256");
            al = unhex("06082a8648ce3d040302", alg); one("ECDSA P-256 SHA-256", k, mds[0], 0, alg, al);
            al = unhex("06082a8648ce3d040303", alg); one("ECDSA P-256 SHA-384", k, mds[1], 0, alg, al);
            al = unhex("06082a8648ce3d040304", alg); one("ECDSA P-256 SHA-512", k, mds[2], 0, alg, al);
            EVP_PKEY_free(k);
            k = EVP_PKEY_Q_keygen(NULL, NULL, "EC", "P-384");
            al = unhex("06082a8648ce3d040302", alg); one("ECDSA P-384 SHA-256", k, mds[0], 0, alg, al);
            al = unhex("06082a8648ce3d040303", alg); one("ECDSA P-384 SHA-384", k, mds[1], 0, alg, al);
            al = unhex("06082a8648ce3d040304", alg); one("ECDSA P-384 SHA-512", k, mds[2], 0, alg, al);
            EVP_PKEY_free(k);
            k = EVP_PKEY_Q_keygen(NULL, NULL, "ED25519");
            al = unhex("06032b6570", alg); one("Ed25519", k, NULL, 0, alg, al);
            EVP_PKEY_free(k);
        }
    }
    printf("crypto: %ld checks against libcrypto, %ld wrong\n", checks, fails);
    return fails != 0;
}
