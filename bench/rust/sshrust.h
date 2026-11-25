/* russh 0.65.4 through bench/rust (its own code, bench_shim.rs). */
#pragma once
#include <stddef.h>
#include <stdint.h>
typedef struct Kx Kx; typedef struct Ciph Ciph;
Kx *rs_kx_new(uint32_t alg, const uint8_t *seed, const uint8_t *vc, size_t, const uint8_t *vs, size_t, const uint8_t *ic, size_t, const uint8_t *is, size_t);
int rs_kx_full(const Kx *, uint8_t *h);
int rs_kx_server(const Kx *, const uint8_t *init, size_t n, uint8_t *out, size_t *outn, uint8_t *h);
Ciph *rs_cipher_new(int gcm, const uint8_t *key64, const uint8_t *iv12);
size_t rs_seal(Ciph *, const uint8_t *p, size_t n, const uint8_t **out);
size_t rs_open(Ciph *, const uint8_t *p, size_t n, const uint8_t **out);
void rs_reset(Ciph *);
int rs_kexinit(const uint8_t *p, size_t n);
size_t rs_channel_data(const uint8_t *p, size_t n);
int rs_keyfile(const uint8_t *p, size_t n, uint8_t *seed);
