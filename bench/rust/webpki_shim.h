/* rustls-webpki 0.103.16 (aws-lc-rs) behind a C ABI: bench/rust/src/lib.rs */
#include <stddef.h>
#include <stdint.h>
int webpki_verify(const uint8_t *chain, size_t chain_len, const uint8_t *anchors, size_t anchors_len,
                  const uint8_t *host, size_t host_len, uint64_t now, uint32_t purpose, char *err, size_t err_cap);
int webpki_parse(const uint8_t *cert, size_t len);
typedef struct Prepared webpki_prepared;
webpki_prepared *webpki_prepare(const uint8_t *anchors, size_t anchors_len);
int webpki_verify_prepared(const webpki_prepared *p, const uint8_t *chain, size_t chain_len, const uint8_t *host,
                           size_t host_len, uint64_t now);
