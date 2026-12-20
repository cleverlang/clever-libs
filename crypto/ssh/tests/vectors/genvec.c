/* Makes tests/vectors/openssh.txt with OpenSSH 10.6p2's own code (its libssh.a): packets of both
 * ciphers, key exchanges (the client's state captured, the server's reply, K as OpenSSH encodes it),
 * exchange hashes, all six derived keys, signed authentication requests, key files.
 *   tests/vectors/make.sh */
#include "includes.h"
#include <sys/types.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sshbuf.h"
#include "sshkey.h"
#include "kex.h"
#include "ssh2.h"
#include "cipher.h"
#include "digest.h"
#include "packet.h"
#include "crypto_api.h"

static uint64_t s = 20261125;
static uint64_t rnd(void) { uint64_t z = (s += 0x9E3779B97F4A7C15ull); z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull; z = (z ^ (z >> 27)) * 0x94D049BB133111EBull; return z ^ (z >> 31); }
static void fill(uint8_t *p, size_t n) { for (size_t i = 0; i < n; i++) p[i] = rnd() >> 24; }
static void hex(const void *p, size_t n) { const uint8_t *b = p; putchar(' '); if (!n) putchar('-'); for (size_t i = 0; i < n; i++) printf("%02x", b[i]); }
#define MUST(c) do { if (!(c)) { fprintf(stderr, "genvec:%d %s\n", __LINE__, #c); exit(1); } } while (0)
static struct sshbuf *buf(const void *p, size_t n) { struct sshbuf *b = sshbuf_new(); MUST(!n || !sshbuf_put(b, p, n)); return b; }

static void packet(int gcm, size_t n, uint32_t seq) {
  uint8_t key[64], iv[12], *pl = malloc(n), pad[32], *plain = malloc(n + 64), *out = malloc(n + 128);
  fill(key, 64); fill(iv, 12); fill(pl, n); fill(pad, 32);
  if (gcm && seq % 3 == 0) memset(iv + 4, 0xff, 8);           /* the counter wraps inside its 64 bits */
  size_t block = gcm ? 16 : 8, p = block - ((1 + n) % block); if (p < 4) p += block;
  if (5 + n + p < 16) p += block;
  size_t len = 1 + n + p;
  POKE_U32(plain, len); plain[4] = p; memcpy(plain + 5, pl, n); memcpy(plain + 5 + n, pad, p);
  struct sshcipher_ctx *c;
  MUST(!cipher_init(&c, cipher_by_name(gcm ? "aes128-gcm@openssh.com" : "chacha20-poly1305@openssh.com"), key, gcm ? 16 : 64, iv, gcm ? 12 : 0, 1));
  unsigned count = gcm ? seq % 5 : 0;
  for (unsigned i = 0; i <= count; i++) MUST(!cipher_crypt(c, seq, out, plain, len, 4, 16));
  printf(gcm ? "gcm" : "chacha"); hex(key, gcm ? 16 : 64); if (gcm) hex(iv, 12); printf(" %u", gcm ? count : seq); hex(pl, n); hex(pad, 32); hex(out, 4 + len + 16); putchar('\n');
  cipher_free(c); free(pl); free(plain); free(out);
}
static struct kex *mk(int mlkem, int server) {
  struct kex *x = kex_new(); x->hash_alg = SSH_DIGEST_SHA256; x->server = server; x->we_need = 64; x->flags = KEX_INITIAL;
  x->kex_type = mlkem ? KEX_KEM_MLKEM768X25519_SHA256 : KEX_C25519_SHA256;
  for (int m = 0; m < MODE_MAX; m++) x->newkeys[m] = calloc(1, sizeof *x->newkeys[m]);
  return x;
}
/* shape: for curve25519, what K's first bytes must look like (the mpint cases) */
static void kexv(int mlkem, int shape) {
  for (;;) {
    struct kex *c = mk(mlkem, 0), *v = mk(mlkem, 1); struct sshbuf *spub, *k1, *k2;
    MUST(!(mlkem ? kex_kem_mlkem768x25519_keypair(c) : kex_c25519_keypair(c)));
    MUST(!(mlkem ? kex_kem_mlkem768x25519_enc(v, c->client_pub, &spub, &k1) : kex_c25519_enc(v, c->client_pub, &spub, &k1)));
    MUST(!(mlkem ? kex_kem_mlkem768x25519_dec(c, spub, &k2) : kex_c25519_dec(c, spub, &k2)));
    MUST(sshbuf_len(k1) == sshbuf_len(k2) && !memcmp(sshbuf_ptr(k1), sshbuf_ptr(k2), sshbuf_len(k1)));
    const u_char *k = sshbuf_ptr(k1); size_t kn = sshbuf_len(k1);
    if (!mlkem && ((shape == 1 && kn != 37) || (shape == 2 && kn != 35) || (shape == 3 && !(kn == 36 && k[4] == 0)) || (shape == 0 && !(kn == 36 && k[4] != 0)))) continue;
    printf("kex %d", mlkem ? 1 : 2); hex(c->c25519_client_key, 32); hex(mlkem ? c->mlkem768_client_key : (u_char *)"", mlkem ? 2400 : 0);
    hex(sshbuf_ptr(c->client_pub), sshbuf_len(c->client_pub)); hex(sshbuf_ptr(spub), sshbuf_len(spub)); hex(k, kn); putchar('\n');
    uint8_t vc[40], vs[200], ic[900], is[600], ks[51], h[64]; size_t vcn = 12 + rnd() % 20, vsn = 12 + rnd() % 180, icn = 100 + rnd() % 800, isn = 100 + rnd() % 500;
    fill(vc, vcn); fill(vs, vsn); fill(ic, icn); fill(is, isn); fill(ks, 51);
    struct sshbuf *b = sshbuf_new();
    MUST(!sshbuf_put_string(b, vc, vcn) && !sshbuf_put_string(b, vs, vsn) && !sshbuf_put_string(b, ic, icn) && !sshbuf_put_string(b, is, isn) && !sshbuf_put_string(b, ks, 51) &&
         !sshbuf_put_stringb(b, c->client_pub) && !sshbuf_put_stringb(b, spub) && !sshbuf_putb(b, k1) && !ssh_digest_buffer(SSH_DIGEST_SHA256, b, h, 64));
    printf("hash"); hex(vc, vcn); hex(vs, vsn); hex(ic, icn); hex(is, isn); hex(ks, 51); hex(sshbuf_ptr(c->client_pub), sshbuf_len(c->client_pub)); hex(sshbuf_ptr(spub), sshbuf_len(spub)); hex(k, kn); hex(h, 32); putchar('\n');
    uint8_t sid[32]; fill(sid, 32);
    struct ssh ssh; memset(&ssh, 0, sizeof ssh); ssh.kex = c; c->flags = 0; MUST(!sshbuf_put(c->session_id, sid, 32));
    MUST(!kex_derive_keys(&ssh, h, 32, k1));
    printf("kdf"); hex(k, kn); hex(h, 32); hex(sid, 32);
    hex(c->newkeys[MODE_OUT]->enc.iv, 64); hex(c->newkeys[MODE_IN]->enc.iv, 64); hex(c->newkeys[MODE_OUT]->enc.key, 64); hex(c->newkeys[MODE_IN]->enc.key, 64); hex(c->newkeys[MODE_OUT]->mac.key, 64); hex(c->newkeys[MODE_IN]->mac.key, 64); putchar('\n');
    return;
  }
}
static void auth(const char *user) {
  struct sshkey *k; uint8_t sid[32]; u_char *sig; size_t sn; fill(sid, 32);
  MUST(!sshkey_generate(KEY_ED25519, 256, &k));
  struct sshbuf *b = sshbuf_new(), *m = sshbuf_new();           /* sshconnect2.c: sign_and_send_pubkey */
  MUST(!sshbuf_put_string(b, sid, 32) && !sshbuf_put_u8(m, SSH2_MSG_USERAUTH_REQUEST) && !sshbuf_put_cstring(m, user) && !sshbuf_put_cstring(m, "ssh-connection") &&
       !sshbuf_put_cstring(m, "publickey") && !sshbuf_put_u8(m, 1) && !sshbuf_put_cstring(m, "ssh-ed25519") && !sshkey_puts(k, m) && !sshbuf_putb(b, m));
  MUST(!sshkey_sign(k, &sig, &sn, sshbuf_ptr(b), sshbuf_len(b), "ssh-ed25519", NULL, NULL, 0) && !sshbuf_put_string(m, sig, sn));
  printf("auth"); hex(sid, 32); hex(k->ed25519_sk, 32); hex(user, strlen(user)); hex(sshbuf_ptr(m), sshbuf_len(m)); putchar('\n');
}
static void keyfile(const char *comment, const char *pass, const char *cipher) {
  struct sshkey *k; struct sshbuf *b = sshbuf_new();
  MUST(!sshkey_generate(KEY_ED25519, 256, &k) && !sshkey_private_to_fileblob(k, b, pass, comment, SSHKEY_PRIVATE_OPENSSH, cipher, 1));
  printf(*pass ? "keyenc" : "keyfile"); hex(sshbuf_ptr(b), sshbuf_len(b)); hex(k->ed25519_sk, 32); hex(k->ed25519_pk, 32); putchar('\n');
}
int main(void) {
  printf("# made by tests/vectors/genvec.c with OpenSSH 10.6p2's libssh.a; do not edit\n");
  static const size_t sizes[] = { 1, 2, 3, 7, 8, 11, 12, 31, 63, 64, 65, 110, 111, 119, 120, 121, 127, 128, 500, 503, 504, 505, 511, 512, 513, 1024, 1080, 1087, 1088, 1089, 1200, 1664, 4096, 16384 };
  for (int g = 0; g < 2; g++) for (size_t i = 0; i < sizeof sizes / sizeof *sizes; i++) packet(g, sizes[i], i == 5 ? 0xFFFFFFFEu : i < 2 ? i : (uint32_t)rnd());
  for (int i = 0; i < 6; i++) kexv(1, 0);
  for (int i = 0; i < 12; i++) kexv(0, i % 4 == 3 ? 2 : i % 4);
  auth("root"); auth("a"); auth("a user with spaces and a long name that goes on and on and on and on and on and on and on and on and on and on");
  keyfile("", "", NULL); keyfile("x", "", NULL); keyfile("user@host", "", NULL); keyfile("a rather longer comment than most people write, for the padding", "", NULL);
  for (int i = 0; i < 9; i++) { char c[16] = "abcdefghi"; c[i] = 0; keyfile(c, "", NULL); }
  keyfile("secret", "passphrase", NULL); keyfile("secret", "passphrase", "chacha20-poly1305@openssh.com");
  return 0;
}
void pkcs11_key_free(struct sshkey *k) { abort(); }
int pkcs11_sign(void) { abort(); }
int sshsk_sign(void) { abort(); }
