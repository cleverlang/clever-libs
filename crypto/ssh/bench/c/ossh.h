/* OpenSSH 10.6p2's libssh.a behind plain C calls (ossh.c). */
#pragma once
#include <stddef.h>
#include <stdint.h>
typedef struct okx okx; typedef struct ociph ociph;
okx *os_kx_new(int mlkem, const uint8_t *keytext, size_t n, const uint8_t *vc, size_t, const uint8_t *vs, size_t, const uint8_t *ic, size_t, const uint8_t *is, size_t);
int os_kx_client_init(okx *);                                   /* keygen; the share stays in the state */
int os_kx_server(okx *);                                        /* share, hash, signature, keys */
int os_kx_client_finish(okx *, uint8_t *h);                     /* secret, hash, verification, keys */
ociph *os_cipher_new(int gcm, const uint8_t *key, const uint8_t *iv);
size_t os_seal(ociph *, uint32_t seq, const uint8_t *p, size_t n, uint8_t *out);
size_t os_open(ociph *, uint32_t seq, const uint8_t *pkt, size_t n, uint8_t *out);   /* payload at out + 5 */
int os_kexinit(const uint8_t *payload, size_t n);
size_t os_channel_data(const uint8_t *payload, size_t n);
int os_keyfile(const uint8_t *text, size_t n, uint8_t *seed);
