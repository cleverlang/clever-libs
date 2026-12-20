/* OpenSSH 10.6p2's own code for the benchmark: each call does what kexgen.c, packet.c, kex.c and
 * channels.c do with the same library functions (the sockets and the packet queue left out). */
#include "includes.h"
#include <sys/types.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <openssl/evp.h>
#include "ssherr.h"
#include "sshbuf.h"
#include "sshkey.h"
#include "kex.h"
#include "ssh2.h"
#include "cipher.h"
#include "digest.h"
#include "packet.h"
#include "match.h"
#include "myproposal.h"
#include "crypto_api.h"
#include "ossh.h"

struct okx {
  struct ssh ssh[2]; struct kex *kex[2];                        /* 0 the client, 1 the server */
  struct sshkey *key;
  struct sshbuf *vc, *vs, *ic, *is;                             /* KEXINITs without their message byte */
  struct sshbuf *host_blob, *server_pub, *sig;
  int mlkem;
};
static struct sshbuf *buf(const void *p, size_t n) { struct sshbuf *b = sshbuf_new(); if (n && sshbuf_put(b, p, n)) abort(); return b; }

okx *os_kx_new(int mlkem, const uint8_t *text, size_t n, const uint8_t *vc, size_t vcn, const uint8_t *vs, size_t vsn, const uint8_t *ic, size_t icn, const uint8_t *is, size_t isn) {
  okx *k = calloc(1, sizeof *k);
  struct sshbuf *t = buf(text, n);
  char *comment = NULL;
  if (sshkey_parse_private_fileblob(t, "", &k->key, &comment)) return NULL;
  free(comment); sshbuf_free(t);
  k->mlkem = mlkem;
  k->vc = buf(vc, vcn); k->vs = buf(vs, vsn); k->ic = buf(ic + 1, icn - 1); k->is = buf(is + 1, isn - 1);
  for (int i = 0; i < 2; i++) {
    struct kex *x = kex_new();
    x->hash_alg = SSH_DIGEST_SHA256; x->server = i; x->we_need = 64; x->flags = KEX_INITIAL;
    x->kex_type = mlkem ? KEX_KEM_MLKEM768X25519_SHA256 : KEX_C25519_SHA256;
    for (int m = 0; m < MODE_MAX; m++) x->newkeys[m] = calloc(1, sizeof *x->newkeys[m]);
    k->kex[i] = x; k->ssh[i].kex = x;
  }
  k->server_pub = sshbuf_new(); k->sig = sshbuf_new(); k->host_blob = sshbuf_new();
  return k;
}
/* kexgen.c: kex_gen_hash */
static int gen_hash(okx *k, const struct sshbuf *host, const struct sshbuf *cpub, const struct sshbuf *spub, const struct sshbuf *secret, u_char *hash) {
  struct sshbuf *b = sshbuf_new();
  if (sshbuf_put_stringb(b, k->vc) || sshbuf_put_stringb(b, k->vs) ||
      sshbuf_put_u32(b, sshbuf_len(k->ic) + 1) || sshbuf_put_u8(b, SSH2_MSG_KEXINIT) || sshbuf_putb(b, k->ic) ||
      sshbuf_put_u32(b, sshbuf_len(k->is) + 1) || sshbuf_put_u8(b, SSH2_MSG_KEXINIT) || sshbuf_putb(b, k->is) ||
      sshbuf_put_stringb(b, host) || sshbuf_put_stringb(b, cpub) || sshbuf_put_stringb(b, spub) || sshbuf_putb(b, secret)) return 0;
  int r = ssh_digest_buffer(SSH_DIGEST_SHA256, b, hash, SSH_DIGEST_MAX_LENGTH);
  sshbuf_free(b);
  return r == 0;
}
static int keys(okx *k, int i, u_char *hash, const struct sshbuf *secret) {
  struct kex *x = k->kex[i];
  sshbuf_reset(x->session_id);
  for (int m = 0; m < MODE_MAX; m++) {
    free(x->newkeys[m]->enc.iv); free(x->newkeys[m]->enc.key); free(x->newkeys[m]->mac.key);
    x->newkeys[m]->enc.iv = x->newkeys[m]->enc.key = x->newkeys[m]->mac.key = NULL;
  }
  return kex_derive_keys(&k->ssh[i], hash, 32, secret) == 0;
}
int os_kx_client_init(okx *k) {
  struct kex *x = k->kex[0];
  sshbuf_free(x->client_pub); x->client_pub = NULL;
  return (k->mlkem ? kex_kem_mlkem768x25519_keypair(x) : kex_c25519_keypair(x)) == 0;
}
/* kexgen.c: input_kex_gen_init */
int os_kx_server(okx *k) {
  struct kex *x = k->kex[1];
  struct sshbuf *spub = NULL, *secret = NULL, *cpub = sshbuf_fromb(k->kex[0]->client_pub);
  u_char hash[SSH_DIGEST_MAX_LENGTH], *sig = NULL; size_t slen = 0;
  int ok = (k->mlkem ? kex_kem_mlkem768x25519_enc(x, cpub, &spub, &secret) : kex_c25519_enc(x, cpub, &spub, &secret)) == 0;
  sshbuf_reset(k->host_blob); sshbuf_reset(k->server_pub); sshbuf_reset(k->sig);
  ok = ok && sshkey_putb(k->key, k->host_blob) == 0 && gen_hash(k, k->host_blob, cpub, spub, secret, hash);
  ok = ok && sshkey_sign(k->key, &sig, &slen, hash, 32, "ssh-ed25519", NULL, NULL, 0) == 0;
  ok = ok && sshbuf_putb(k->server_pub, spub) == 0 && sshbuf_put(k->sig, sig, slen) == 0 && keys(k, 1, hash, secret);
  sshbuf_free(spub); sshbuf_free(secret); sshbuf_free(cpub); free(sig);
  return ok;
}
/* kexgen.c: input_kex_gen_reply */
int os_kx_client_finish(okx *k, uint8_t *h) {
  struct kex *x = k->kex[0];
  struct sshbuf *host = sshbuf_fromb(k->host_blob), *secret = NULL; struct sshkey *hk = NULL;
  u_char hash[SSH_DIGEST_MAX_LENGTH];
  int ok = sshkey_from_blob(sshbuf_ptr(host), sshbuf_len(host), &hk) == 0;
  ok = ok && (k->mlkem ? kex_kem_mlkem768x25519_dec(x, k->server_pub, &secret) : kex_c25519_dec(x, k->server_pub, &secret)) == 0;
  ok = ok && gen_hash(k, host, x->client_pub, k->server_pub, secret, hash);
  ok = ok && sshkey_verify(hk, sshbuf_ptr(k->sig), sshbuf_len(k->sig), hash, 32, "ssh-ed25519", 0, NULL) == 0 && keys(k, 0, hash, secret);
  if (ok) memcpy(h, hash, 32);
  sshbuf_free(host); sshbuf_free(secret); sshkey_free(hk);
  return ok;
}

struct ociph { struct sshcipher_ctx *e, *d; int gcm; };
ociph *os_cipher_new(int gcm, const uint8_t *key, const uint8_t *iv) {
  ociph *c = calloc(1, sizeof *c); c->gcm = gcm;
  const struct sshcipher *s = cipher_by_name(gcm ? "aes128-gcm@openssh.com" : "chacha20-poly1305@openssh.com");
  if (cipher_init(&c->e, s, key, gcm ? 16 : 64, iv, gcm ? 12 : 0, 1) || cipher_init(&c->d, s, key, gcm ? 16 : 64, iv, gcm ? 12 : 0, 0)) return NULL;
  return c;
}
/* packet.c: ssh_packet_send2_wrapped, the AEAD path, zero padding */
size_t os_seal(ociph *c, uint32_t seq, const uint8_t *p, size_t n, uint8_t *out) {
  static uint8_t plain[300000];
  size_t block = c->gcm ? 16 : 8, pad = block - ((1 + n) % block);
  if (pad < 4) pad += block;
  size_t len = 1 + n + pad;
  POKE_U32(plain, len); plain[4] = pad; memcpy(plain + 5, p, n); memset(plain + 5 + n, 0, pad);
  if (cipher_crypt(c->e, seq, out, plain, len, 4, 16)) return 0;
  return 4 + len + 16;
}
size_t os_open(ociph *c, uint32_t seq, const uint8_t *pkt, size_t n, uint8_t *out) {
  u_int len;
  if (cipher_get_length(c->d, &len, seq, pkt, n) || (size_t)len + 20 != n) return 0;
  if (cipher_crypt(c->d, seq, out, pkt, len, 4, 16)) return 0;
  u_int pad = out[4];
  if (pad < 4 || pad + 1 > len) return 0;
  return len - pad - 1;
}
/* kex.c: kex_buf2prop and the choices of kex_choose_conf (match_list) */
int os_kexinit(const uint8_t *p, size_t n) {
  struct sshbuf *b = buf(p + 1, n - 1); char **prop = NULL; int follows, ok;
  ok = kex_buf2prop(b, &follows, &prop) == 0;
  sshbuf_free(b);
  static const char *mine[6] = { KEX_SERVER_KEX, KEX_DEFAULT_PK_ALG, KEX_SERVER_ENCRYPT, KEX_SERVER_ENCRYPT, KEX_DEFAULT_COMP, KEX_DEFAULT_COMP };
  static const int at[6] = { PROPOSAL_KEX_ALGS, PROPOSAL_SERVER_HOST_KEY_ALGS, PROPOSAL_ENC_ALGS_CTOS, PROPOSAL_ENC_ALGS_STOC, PROPOSAL_COMP_ALGS_CTOS, PROPOSAL_COMP_ALGS_STOC };
  for (int i = 0; ok && i < 6; i++) { char *m = match_list(prop[at[i]], mine[i], NULL); ok = m != NULL; free(m); }
  int strict = ok && kex_has_any_alg(prop[PROPOSAL_KEX_ALGS], "kex-strict-c-v00@openssh.com");
  if (prop) kex_prop_free(prop);
  return ok ? strict : -1;
}
/* channels.c: channel_input_data's parsing */
size_t os_channel_data(const uint8_t *p, size_t n) {
  struct sshbuf *b = sshbuf_from(p, n); u_char t; u_int32_t id; const u_char *d; size_t dn; size_t r = (size_t)-1;
  if (!sshbuf_get_u8(b, &t) && !sshbuf_get_u32(b, &id) && !sshbuf_get_string_direct(b, &d, &dn) && sshbuf_len(b) == 0) r = id + dn;
  sshbuf_free(b);
  return r;
}
int os_keyfile(const uint8_t *text, size_t n, uint8_t *seed) {
  struct sshbuf *t = buf(text, n); struct sshkey *k = NULL; char *c = NULL;
  int ok = sshkey_parse_private_fileblob(t, "", &k, &c) == 0 && k->type == KEY_ED25519;
  if (ok) memcpy(seed, k->ed25519_sk, 32);
  sshbuf_free(t); sshkey_free(k); free(c);
  return ok;
}
/* smartcard and FIDO keys, which libssh.a leaves to its programs: never reached here */
void pkcs11_key_free(struct sshkey *k) { abort(); }
int pkcs11_sign(void) { abort(); }
int sshsk_sign(void) { abort(); }
