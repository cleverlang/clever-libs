/* clever-ssh, russh 0.65.4 and OpenSSH 10.6p2 in one process, alternating. Each row and round times
 * every implementation in turn (the order rotates each round) over a count calibrated to about MS
 * milliseconds; every loop checks every result. Before anything is timed, the implementations are
 * checked against each other (`verify`). Prints one line per row, implementation and round:
 * `row impl round ns_per_op`; bench/report.py makes the tables.
 *   bench ROUNDS MS KEYFILE [ROWPREFIX] */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "clever_ssh.h"
#include "ossh.h"
#include "sshrust.h"

#define MUST(c) do { if (!(c)) { fprintf(stderr, "bench: %s:%d %s\n", __FILE__, __LINE__, #c); abort(); } } while (0)
#define KEEP(p) __asm__ volatile("" : : "r"(p) : "memory")
static uint64_t ns_now(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }

static uint8_t keytext[4096]; static size_t keytext_n;
static uint8_t seed[32], pk[32], hostblob[51];
static const char VC[] = "SSH-2.0-OpenSSH_10.6", VS[] = "SSH-2.0-cleverssh_0.1";
static uint8_t IC[4096], IS[4096]; static size_t icn, isn;

/* a KEXINIT as OpenSSH 10.6's ssh sends it (1572-byte class), and our own */
static size_t lst(uint8_t *o, const char *s) { size_t n = strlen(s); o[0] = n >> 24; o[1] = n >> 16; o[2] = n >> 8; o[3] = n; memcpy(o + 4, s, n); return n + 4; }
static void kexinits(void) {
  const char *l[10] = {
    "mlkem768x25519-sha256,sntrup761x25519-sha512,sntrup761x25519-sha512@openssh.com,curve25519-sha256,curve25519-sha256@libssh.org,ecdh-sha2-nistp256,ecdh-sha2-nistp384,ecdh-sha2-nistp521,diffie-hellman-group-exchange-sha256,diffie-hellman-group16-sha512,diffie-hellman-group18-sha512,diffie-hellman-group14-sha256,ext-info-c,kex-strict-c-v00@openssh.com",
    "ssh-ed25519-cert-v01@openssh.com,ecdsa-sha2-nistp256-cert-v01@openssh.com,ecdsa-sha2-nistp384-cert-v01@openssh.com,ecdsa-sha2-nistp521-cert-v01@openssh.com,sk-ssh-ed25519-cert-v01@openssh.com,sk-ecdsa-sha2-nistp256-cert-v01@openssh.com,rsa-sha2-512-cert-v01@openssh.com,rsa-sha2-256-cert-v01@openssh.com,ssh-ed25519,ecdsa-sha2-nistp256,ecdsa-sha2-nistp384,ecdsa-sha2-nistp521,sk-ssh-ed25519@openssh.com,sk-ecdsa-sha2-nistp256@openssh.com,rsa-sha2-512,rsa-sha2-256",
    "chacha20-poly1305@openssh.com,aes128-gcm@openssh.com,aes256-gcm@openssh.com,aes128-ctr,aes192-ctr,aes256-ctr",
    "chacha20-poly1305@openssh.com,aes128-gcm@openssh.com,aes256-gcm@openssh.com,aes128-ctr,aes192-ctr,aes256-ctr",
    "umac-64-etm@openssh.com,umac-128-etm@openssh.com,hmac-sha2-256-etm@openssh.com,hmac-sha2-512-etm@openssh.com,hmac-sha1-etm@openssh.com,umac-64@openssh.com,umac-128@openssh.com,hmac-sha2-256,hmac-sha2-512,hmac-sha1",
    "umac-64-etm@openssh.com,umac-128-etm@openssh.com,hmac-sha2-256-etm@openssh.com,hmac-sha2-512-etm@openssh.com,hmac-sha1-etm@openssh.com,umac-64@openssh.com,umac-128@openssh.com,hmac-sha2-256,hmac-sha2-512,hmac-sha1",
    "none,zlib@openssh.com", "none,zlib@openssh.com", "", "" };
  IC[0] = 20; for (int i = 0; i < 16; i++) IC[1 + i] = i * 17;
  icn = 17; for (int i = 0; i < 10; i++) icn += lst(IC + icn, l[i]);
  memset(IC + icn, 0, 5); icn += 5;
  uint8_t e[96] = { 1 }; isn = ssh_kexinit_write(IS, sizeof IS, true, e); MUST(isn < 1024);
}

/* ---- key exchange: both sides, host key signature made and verified, both sides' keys derived ---- */
static void client_hash(uint8_t h[32], const uint8_t *q, size_t qn, const uint8_t *r, size_t rn, const uint8_t k[40], uint64_t kn) {
  ssh_exchange_hash(h, (const uint8_t *)VC, sizeof VC - 1, (const uint8_t *)VS, sizeof VS - 1, IC, icn, IS, isn, hostblob, 51, q, qn, r, rn, k, kn);
}
typedef struct { uint8_t q[1216], priv[32], dk[2400], r[1120], sig[64], hc[32], hs[32], kc[64], kd[64]; size_t qn, rn; } ckx;
static void cl_client_init(ckx *c, int alg) { uint8_t e[96]; arc4random_buf(e, 96); c->qn = ssh_kex_client_init(alg, c->q, c->priv, c->dk, e); }
static void cl_server(ckx *c, int alg) {
  uint8_t e[96], k[40]; arc4random_buf(e, 96);
  uint64_t kn = ssh_kex_server(alg, c->r, k, c->q, c->qn, e); MUST(kn <= 40);
  c->rn = alg == 1 ? 1120 : 32;
  client_hash(c->hs, c->q, c->qn, c->r, c->rn, k, kn);
  ssh_ed25519_sign(c->sig, seed, pk, c->hs, 32);
  ssh_kdf(c->kc, k, kn, c->hs, 'C', c->hs); ssh_kdf(c->kd, k, kn, c->hs, 'D', c->hs);
}
static void cl_client_finish(ckx *c, int alg) {
  uint8_t k[40], a[64], b[64];
  uint64_t kn = ssh_kex_client_finish(alg, k, c->priv, c->dk, c->r, c->rn); MUST(kn <= 40);
  client_hash(c->hc, c->q, c->qn, c->r, c->rn, k, kn);
  MUST(ssh_ed25519_verify(pk, c->sig, c->hc, 32));
  ssh_kdf(a, k, kn, c->hc, 'C', c->hc); ssh_kdf(b, k, kn, c->hc, 'D', c->hc);
  MUST(!memcmp(a, c->kc, 64) && !memcmp(b, c->kd, 64));
}
static uint64_t kex(int impl, int alg, uint64_t n) {
  static Kx *rk[3]; static okx *ok[3];
  if (!rk[alg]) rk[alg] = rs_kx_new(alg, seed, (const uint8_t *)VC, sizeof VC - 1, (const uint8_t *)VS, sizeof VS - 1, IC, icn, IS, isn);
  if (!ok[alg]) ok[alg] = os_kx_new(alg == 1, keytext, keytext_n, (const uint8_t *)VC, sizeof VC - 1, (const uint8_t *)VS, sizeof VS - 1, IC, icn, IS, isn);
  MUST(ok[alg]);
  static ckx c; uint8_t h[32];
  uint64_t t = ns_now();
  for (uint64_t i = 0; i < n; i++) {
    if (impl == 0) { cl_client_init(&c, alg); cl_server(&c, alg); cl_client_finish(&c, alg); MUST(!memcmp(c.hc, c.hs, 32)); }
    else if (impl == 1) { MUST(rs_kx_full(rk[alg], h)); }
    else { MUST(os_kx_client_init(ok[alg]) && os_kx_server(ok[alg]) && os_kx_client_finish(ok[alg], h)); }
  }
  return ns_now() - t;
}

/* ---- packets: what 0 seal, 1 open, 2 both ---- */
static uint8_t K64[64], IV[12], PAD[32], payload[40000], *ring; static uint8_t ctxc[1552];
#define SLOT 33000
static size_t cl_seal(int gcm, uint64_t i, uint8_t *out, size_t n) {
  return gcm ? ssh_gcm_seal(out, SLOT, ctxc, i, payload, n, PAD) : ssh_cp_seal(out, SLOT, K64, i, payload, n, PAD);
}
static size_t cl_open(int gcm, uint64_t i, uint8_t *out, const uint8_t *pkt, size_t n) {
  if (gcm) return ssh_gcm_open(out, SLOT, ctxc, i, pkt, n);
  MUST(ssh_cp_length(K64, i, pkt) + 20 == n);
  return ssh_cp_open(out, SLOT, K64, i, pkt, n);
}
static uint64_t packets(int impl, int gcm, size_t size, int what, uint64_t n) {
  static uint8_t out[SLOT + 64], back[SLOT + 64]; const uint8_t *p, *q;
  Ciph *rc = impl == 1 ? rs_cipher_new(gcm, K64, IV) : NULL;
  ociph *oc = impl == 2 ? os_cipher_new(gcm, K64, IV) : NULL;
  uint64_t ns = 0, done = 0; size_t len = 0;
  if (what != 1) {
    uint64_t t = ns_now();
    for (uint64_t i = 0; i < n; i++) {
      KEEP(payload);
      if (impl == 0) { len = cl_seal(gcm, i, out, size); MUST(len > size && len < SLOT); if (what == 2) MUST(cl_open(gcm, i, back, out, len) == size); }
      else if (impl == 1) { len = rs_seal(rc, payload, size, &p); if (what == 2) MUST(rs_open(rc, p, len, &q) == size); }
      else { len = os_seal(oc, i, payload, size, out); MUST(len); if (what == 2) MUST(os_open(oc, i, out, len, back) == size); }
      KEEP(out);
    }
    ns = ns_now() - t; done = n;
    if (what == 2) MUST(!memcmp(impl == 0 ? back : impl == 1 ? q : back + 5, payload, size));
  } else {
    uint64_t batch = n < 32 ? n : 32; size_t lens[32];
    while (done < n) {
      for (uint64_t j = 0; j < batch; j++) {
        uint8_t *s = ring + j * SLOT;
        if (impl == 0) lens[j] = cl_seal(gcm, done + j, s, size);
        else if (impl == 1) { lens[j] = rs_seal(rc, payload, size, &p); memcpy(s, p, lens[j]); }
        else lens[j] = os_seal(oc, done + j, payload, size, s);
      }
      uint64_t t = ns_now();
      for (uint64_t j = 0; j < batch; j++) {
        const uint8_t *s = ring + j * SLOT;
        if (impl == 0) MUST(cl_open(gcm, done + j, back, s, lens[j]) == size);
        else if (impl == 1) MUST(rs_open(rc, s, lens[j], &q) == size);
        else MUST(os_open(oc, done + j, s, lens[j], back) == size);
      }
      ns += ns_now() - t; done += batch;
      MUST(!memcmp(impl == 0 ? back : impl == 1 ? q : back + 5, payload, size));
    }
    ns = (uint64_t)((double)ns * n / done);
  }
  return ns;
}

/* ---- parsing: 0 KEXINIT, 1 CHANNEL_DATA of 1024 bytes, 2 openssh-key-v1 ---- */
static uint8_t chdata[2048]; static size_t chdata_n;
static uint64_t chst[256]; static uint8_t chks[5728];
static void channel_setup(void) {                        /* a session with channel 0 open and a full window */
  uint64_t v = 0x7373682d636c7631ull, ev[8]; uint8_t o[64];
  memset(chst, 0, sizeof chst); chst[0] = v; chst[26] = 2;
  MUST(ssh_channel_open(chst, o, sizeof o, (const uint8_t *)"session", 7, 0xFFFFFFFFull, 32768, ev) < 64 && ev[0] == 0);
  uint8_t c[17] = { 91, 0, 0, 0, 0, 0, 0, 0, 7, 0, 32, 0, 0, 0, 0, 128, 0 };
  MUST(ssh_channel_in(chst, chks, c, 17, ev) == 0);
  chdata[0] = 94; chdata[8] = 4; chdata[5] = 0; chdata[6] = 0; chdata[7] = 4; chdata[8] = 0; chdata_n = 9 + 1024;
}
static uint64_t parse(int impl, int what, uint64_t n) {
  uint64_t ki[128], r[8], ev[8]; uint8_t s[32], p[32];
  if (what == 1) channel_setup();
  uint64_t t = ns_now();
  for (uint64_t i = 0; i < n; i++) {
    if (what == 0) {
      KEEP(IC);
      if (impl == 0) MUST(ssh_kexinit_parse(IC, icn, ki) == 0 && ssh_negotiate(ki, true, r) == 0 && r[3] == 1);
      else if (impl == 1) MUST(rs_kexinit(IC, icn) == 1);
      else MUST(os_kexinit(IC, icn) == 1);
    } else if (what == 1) {
      KEEP(chdata);
      if (impl == 0) { chst[64 + 2] = 0xFFFFFFFFull; MUST(ssh_channel_in(chst, chks, chdata, chdata_n, ev) == 0 && ev[3] == 1024); }
      else if (impl == 1) MUST(rs_channel_data(chdata, chdata_n) == 1024);
      else MUST(os_channel_data(chdata, chdata_n) == 1024);
    } else {
      KEEP(keytext);
      if (impl == 0) MUST(ssh_keyfile_parse(s, p, keytext, keytext_n) == 0);
      else if (impl == 1) MUST(rs_keyfile(keytext, keytext_n, s));
      else MUST(os_keyfile(keytext, keytext_n, s));
    }
  }
  return ns_now() - t;
}

/* ---- before timing: the implementations agree ---- */
static void verify(void) {
  uint8_t s2[32], s3[32], h[32]; long checks = 0;
  MUST(rs_keyfile(keytext, keytext_n, s2) && os_keyfile(keytext, keytext_n, s3) && !memcmp(seed, s2, 32) && !memcmp(seed, s3, 32)); checks += 2;
  for (int gcm = 0; gcm < 2; gcm++) {
    Ciph *rc = rs_cipher_new(gcm, K64, IV); ociph *oc = os_cipher_new(gcm, K64, IV);
    for (int i = 0; i < 4; i++) {
      static const size_t sz[4] = { 64, 1024, 16384, 32768 }; size_t n = sz[i];
      static uint8_t a[SLOT], b[SLOT], o[SLOT + 64]; const uint8_t *p, *q;
      size_t la = cl_seal(gcm, i, a, n), lr = rs_seal(rc, payload, n, &p), lo = os_seal(oc, i, payload, n, b);
      MUST(la == lr && la == lo && !memcmp(a, b, la));                  /* Clever's packet is OpenSSH's, byte for byte */
      if (!gcm) MUST(!memcmp(a, p, la));                                 /* and russh's (its GCM padding is random) */
      MUST(rs_open(rc, a, la, &q) == n && !memcmp(q, payload, n));       /* each opens Clever's */
      MUST(os_open(oc, i, a, la, o) == n && !memcmp(o + 5, payload, n));
      checks += 4;
    }
  }
  for (int alg = 1; alg <= 2; alg++) {                                    /* Clever's client with russh's server */
    Kx *rk = rs_kx_new(alg, seed, (const uint8_t *)VC, sizeof VC - 1, (const uint8_t *)VS, sizeof VS - 1, IC, icn, IS, isn);
    for (int i = 0; i < 20; i++) {
      static ckx c; static uint8_t m[1300], r[1400]; size_t rn; uint8_t k[40];
      cl_client_init(&c, alg);
      m[0] = 30; m[1] = 0; m[2] = 0; m[3] = c.qn >> 8; m[4] = c.qn; memcpy(m + 5, c.q, c.qn);
      MUST(rs_kx_server(rk, m, 5 + c.qn, r, &rn, h));
      c.rn = rn - 147;
      uint64_t kn = ssh_kex_client_finish(alg, k, c.priv, c.dk, r + 60, c.rn); MUST(kn <= 40);
      client_hash(c.hc, c.q, c.qn, r + 60, c.rn, k, kn);
      MUST(!memcmp(c.hc, h, 32) && ssh_ed25519_verify(pk, r + rn - 64, c.hc, 32)); checks++;
    }
  }
  printf("# verified before timing: %ld cross-checks (packets byte for byte, exchange hashes, signatures, key files)\n", checks);
}

typedef struct { const char *name; int kind, a, b, c; } Row;
static uint64_t run(const Row *r, int impl, uint64_t n) {
  return r->kind == 0 ? kex(impl, r->a, n) : r->kind == 1 ? packets(impl, r->a, r->b, r->c, n) : parse(impl, r->a, n);
}
int main(int argc, char **argv) {
  int rounds = atoi(argv[1]); double ms = atof(argv[2]); const char *only = argc > 4 ? argv[4] : "";
  FILE *f = fopen(argv[3], "rb"); MUST(f); keytext_n = fread(keytext, 1, sizeof keytext, f); fclose(f);
  MUST(ssh_keyfile_parse(seed, pk, keytext, keytext_n) == 0);
  hostblob[3] = 11; memcpy(hostblob + 4, "ssh-ed25519", 11); hostblob[18] = 32; memcpy(hostblob + 19, pk, 32);
  kexinits(); ring = malloc(32 * SLOT);
  for (int i = 0; i < 64; i++) K64[i] = i * 5 + 1; for (int i = 0; i < 12; i++) IV[i] = i + 9;
  for (size_t i = 0; i < sizeof payload; i++) payload[i] = i * 7 + 3;
  ssh_gcm_init(ctxc, K64, IV);
  verify();
  static const Row rows[] = {
    {"kex/mlkem768x25519-sha256+ed25519", 0, 1}, {"kex/curve25519-sha256+ed25519", 0, 2},
    {"chacha-seal+open/64", 1, 0, 64, 2}, {"chacha-seal+open/1024", 1, 0, 1024, 2}, {"chacha-seal+open/16384", 1, 0, 16384, 2}, {"chacha-seal+open/32768", 1, 0, 32768, 2},
    {"chacha-seal/64", 1, 0, 64, 0}, {"chacha-seal/1024", 1, 0, 1024, 0}, {"chacha-seal/16384", 1, 0, 16384, 0}, {"chacha-seal/32768", 1, 0, 32768, 0},
    {"chacha-open/64", 1, 0, 64, 1}, {"chacha-open/1024", 1, 0, 1024, 1}, {"chacha-open/16384", 1, 0, 16384, 1}, {"chacha-open/32768", 1, 0, 32768, 1},
    {"gcm-seal+open/64", 1, 1, 64, 2}, {"gcm-seal+open/1024", 1, 1, 1024, 2}, {"gcm-seal+open/16384", 1, 1, 16384, 2},
    {"gcm-seal/64", 1, 1, 64, 0}, {"gcm-seal/1024", 1, 1, 1024, 0}, {"gcm-seal/16384", 1, 1, 16384, 0},
    {"gcm-open/64", 1, 1, 64, 1}, {"gcm-open/1024", 1, 1, 1024, 1}, {"gcm-open/16384", 1, 1, 16384, 1},
    {"parse/kexinit+negotiate", 2, 0}, {"parse/channel-data-1024", 2, 1}, {"parse/openssh-key-v1", 2, 2},
  };
  static const char *impls[3] = { "clever", "russh", "openssh" };
  for (size_t k = 0; k < sizeof rows / sizeof *rows; k++) {
    if (strncmp(rows[k].name, only, strlen(only))) continue;
    uint64_t n[3];
    for (int i = 0; i < 3; i++) {
      n[i] = 4;
      for (;;) { uint64_t t = run(&rows[k], i, n[i]); if (t > 4000000 || n[i] > 1ull << 32) { n[i] = (uint64_t)((double)n[i] * ms * 1e6 / (double)t) + 1; break; } n[i] *= 4; }
    }
    for (int r = 0; r < rounds; r++) for (int j = 0; j < 3; j++) {
      int i = (r + j) % 3;
      uint64_t t = run(&rows[k], i, n[i]);
      printf("%s %s %d %.3f\n", rows[k].name, impls[i], r, (double)t / (double)n[i]);
      fflush(stdout);
    }
  }
  return 0;
}
