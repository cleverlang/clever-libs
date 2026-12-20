/* OpenSSL 4.1.0 as the reference verifier: X509_verify_cert with X509_V_FLAG_X509_STRICT,
 * the SSL server or client purpose, the host name (or IP address) checked by OpenSSL
 * itself, the given time, and authentication security level 2 (keys of at least 112
 * bits of security, as the CA/B Forum's 2048-bit RSA minimum). Partial chains are not
 * accepted: the path must end at one of the anchors. */
#include "ossl.h"
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/x509.h>
#include <openssl/x509_vfy.h>
#include <openssl/x509v3.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>

/* the next DER element of b[*at, n), or NULL */
static X509 *next_cert(const uint8_t *b, size_t n, size_t *at, int *bad) {
    if (*at >= n) return NULL;
    const uint8_t *p = b + *at;
    X509 *x = d2i_X509(NULL, &p, (long)(n - *at));
    if (!x) { *bad = 1; return NULL; }
    *at = (size_t)(p - b);
    return x;
}

static void put(char *err, size_t cap, const char *s) {
    if (err && cap) { strncpy(err, s, cap - 1); err[cap - 1] = 0; }
}

static int is_ip(const uint8_t *h, size_t n) {
    char tmp[64];
    if (n == 0 || n >= sizeof tmp) return 0;
    memcpy(tmp, h, n); tmp[n] = 0;
    ASN1_OCTET_STRING *o = a2i_IPADDRESS(tmp);
    if (!o) return 0;
    ASN1_OCTET_STRING_free(o);
    return 1;
}

static STACK_OF(X509) *load(const uint8_t *b, size_t n, int *bad) {
    STACK_OF(X509) *sk = sk_X509_new_null();
    size_t at = 0;
    X509 *x;
    while ((x = next_cert(b, n, &at, bad)) != NULL) sk_X509_push(sk, x);
    return sk;
}

static int run(X509_STORE *store, X509 *ee, STACK_OF(X509) *untrusted, const uint8_t *host, size_t host_len,
               uint64_t now, int purpose, char *err, size_t cap) {
    X509_STORE_CTX *ctx = X509_STORE_CTX_new();
    X509_STORE_CTX_init(ctx, store, ee, untrusted);
    X509_VERIFY_PARAM *vp = X509_STORE_CTX_get0_param(ctx);
    X509_VERIFY_PARAM_set_time(vp, (time_t)now);
    X509_VERIFY_PARAM_set_flags(vp, X509_V_FLAG_X509_STRICT);
    X509_VERIFY_PARAM_set_purpose(vp, purpose == 1 ? X509_PURPOSE_SSL_CLIENT : X509_PURPOSE_SSL_SERVER);
    X509_VERIFY_PARAM_set_auth_level(vp, 2);
    int ok = 1;
    if (host_len) {
        char tmp[300];
        size_t n = host_len < sizeof tmp - 1 ? host_len : sizeof tmp - 1;
        memcpy(tmp, host, n); tmp[n] = 0;
        if (is_ip(host, host_len)) ok = X509_VERIFY_PARAM_set1_ip_asc(vp, tmp);
        else ok = X509_VERIFY_PARAM_set1_host(vp, tmp, n);
    }
    int r;
    if (!ok) { put(err, cap, "bad host"); r = 1; }
    else if (X509_verify_cert(ctx) == 1) { put(err, cap, ""); r = 0; }
    else { put(err, cap, X509_verify_cert_error_string(X509_STORE_CTX_get_error(ctx))); r = 1; }
    X509_STORE_CTX_free(ctx);
    ERR_clear_error();
    return r;
}

int ossl_verify(const uint8_t *chain, size_t chain_len, const uint8_t *anchors, size_t anchors_len,
                const uint8_t *host, size_t host_len, uint64_t now, int purpose, char *err, size_t cap) {
    int bad = 0;
    STACK_OF(X509) *certs = load(chain, chain_len, &bad);
    if (sk_X509_num(certs) == 0) { sk_X509_pop_free(certs, X509_free); put(err, cap, "parse: end entity"); ERR_clear_error(); return 1; }
    X509 *ee = sk_X509_shift(certs);
    int abad = 0;
    STACK_OF(X509) *roots = load(anchors, anchors_len, &abad);
    X509_STORE *store = X509_STORE_new();
    for (int i = 0; i < sk_X509_num(roots); i++) X509_STORE_add_cert(store, sk_X509_value(roots, i));
    int r = run(store, ee, certs, host, host_len, now, purpose, err, cap);
    X509_STORE_free(store);
    sk_X509_pop_free(roots, X509_free);
    sk_X509_pop_free(certs, X509_free);
    X509_free(ee);
    ERR_clear_error();
    return r;
}

int ossl_mldsa_verify(uint64_t alg, const uint8_t *key, size_t key_len, const uint8_t *msg, size_t msg_len,
                      const uint8_t *sig, size_t sig_len) {
    const char *name = alg == 10 ? "ML-DSA-44" : alg == 11 ? "ML-DSA-65" : alg == 12 ? "ML-DSA-87" : NULL;
    if (!name) return 0;
    EVP_PKEY *pk = EVP_PKEY_new_raw_public_key_ex(NULL, name, NULL, key, key_len);
    if (!pk) { ERR_clear_error(); return 0; }
    EVP_MD_CTX *mc = EVP_MD_CTX_new();
    int ok = EVP_DigestVerifyInit_ex(mc, NULL, NULL, NULL, NULL, pk, NULL) == 1 &&
             EVP_DigestVerify(mc, sig, sig_len, msg, msg_len) == 1;
    EVP_MD_CTX_free(mc);
    EVP_PKEY_free(pk);
    ERR_clear_error();
    return ok;
}

int ossl_parse(const uint8_t *cert, size_t len) {
    const uint8_t *p = cert;
    X509 *x = d2i_X509(NULL, &p, (long)len);
    int r = x && p == cert + len ? 0 : 1;
    X509_free(x);
    ERR_clear_error();
    return r;
}

struct ossl_prepared { X509_STORE *store; };

ossl_prepared *ossl_prepare(const uint8_t *anchors, size_t anchors_len) {
    ossl_prepared *p = calloc(1, sizeof *p);
    int bad = 0;
    STACK_OF(X509) *roots = load(anchors, anchors_len, &bad);
    p->store = X509_STORE_new();
    for (int i = 0; i < sk_X509_num(roots); i++) X509_STORE_add_cert(p->store, sk_X509_value(roots, i));
    sk_X509_pop_free(roots, X509_free);
    return p;
}

int ossl_verify_prepared(ossl_prepared *p, const uint8_t *chain, size_t chain_len, const uint8_t *host, size_t host_len,
                         uint64_t now) {
    int bad = 0;
    STACK_OF(X509) *certs = load(chain, chain_len, &bad);
    if (sk_X509_num(certs) == 0) { sk_X509_free(certs); return 1; }
    X509 *ee = sk_X509_shift(certs);
    int r = run(p->store, ee, certs, host, host_len, now, 0, NULL, 0);
    sk_X509_pop_free(certs, X509_free);
    X509_free(ee);
    return r;
}
