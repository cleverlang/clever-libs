/* OpenSSL 4.1.0's side of the differential tests and benchmarks (tests/diff/ossl.c) */
#include <stddef.h>
#include <stdint.h>
/* 0 when OpenSSL accepts the path; otherwise 1 and its verify error in err */
int ossl_verify(const uint8_t *chain, size_t chain_len, const uint8_t *anchors, size_t anchors_len,
                const uint8_t *host, size_t host_len, uint64_t now, int purpose, char *err, size_t err_cap);
/* 1 when the ML-DSA signature (alg: 10 ML-DSA-44, 11 -65, 12 -87) of msg verifies under the raw key */
int ossl_mldsa_verify(uint64_t alg, const uint8_t *key, size_t key_len, const uint8_t *msg, size_t msg_len,
                      const uint8_t *sig, size_t sig_len);
/* 0 when d2i_X509 parses the certificate (exactly, nothing after it) */
int ossl_parse(const uint8_t *cert, size_t len);
/* the benchmark: a store with the anchors, kept */
typedef struct ossl_prepared ossl_prepared;
ossl_prepared *ossl_prepare(const uint8_t *anchors, size_t anchors_len);
int ossl_verify_prepared(ossl_prepared *p, const uint8_t *chain, size_t chain_len, const uint8_t *host, size_t host_len,
                         uint64_t now);
