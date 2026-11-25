// ngtcp2 1.26.0 (its packet header, varint and frame code, and its OpenSSL 3.5 crypto helper) and
// nghttp3 1.19.0 (QPACK, dynamic table capacity 0), for the benchmark. Loops are in here, as in
// the Rust harness. Internal headers of ngtcp2 are used where a layer has no public entry point.
#include "ngtcp2_conv.h"
#include "ngtcp2_pkt.h"
#include "shared.h"
#include <nghttp3/nghttp3.h>
#include <ngtcp2/ngtcp2.h>
#include <ngtcp2/ngtcp2_crypto.h>
#include <ngtcp2/ngtcp2_crypto_ossl.h>
#include <openssl/evp.h>
#include <string.h>
#include "ng.h"

struct NgKeys { ngtcp2_crypto_ctx c; ngtcp2_crypto_aead_ctx enc, dec; ngtcp2_crypto_cipher_ctx hp; uint8_t iv[12]; };
static EVP_CIPHER *cc20p, *cc20;

static void keys_init(struct NgKeys *k, uint64_t alg, const uint8_t *secret, int dirs) {
  uint8_t key[32], hp[32];
  static int once;
  if (!once) { once = 1; ngtcp2_crypto_ossl_init(); cc20p = EVP_CIPHER_fetch(0, "ChaCha20-Poly1305", 0); cc20 = EVP_CIPHER_fetch(0, "ChaCha20", 0); }
  ngtcp2_crypto_ctx_initial(&k->c);
  if (alg == 2) { ngtcp2_crypto_aead_init(&k->c.aead, cc20p); k->c.hp.native_handle = cc20; }
  ngtcp2_crypto_derive_packet_protection_key(key, k->iv, hp, NGTCP2_PROTO_VER_V1, &k->c.aead, &k->c.md, secret, 32);
  if (dirs & 1) ngtcp2_crypto_aead_ctx_encrypt_init(&k->enc, &k->c.aead, key, 12);
  if (dirs & 2) ngtcp2_crypto_aead_ctx_decrypt_init(&k->dec, &k->c.aead, key, 12);
  ngtcp2_crypto_cipher_ctx_encrypt_init(&k->hp, &k->c.hp, hp);
}
NgKeys *ng_keys(uint64_t alg, const uint8_t *secret) { NgKeys *k = calloc(1, sizeof *k); keys_init(k, alg, secret, 3); return k; }

static void nonce(uint8_t *n, const uint8_t *iv, uint64_t pn) { memcpy(n, iv, 12); for (int i = 0; i < 8; i++) n[11 - i] ^= (uint8_t)(pn >> (8 * i)); }

size_t ng_protect(NgKeys *k, uint8_t *buf, size_t h, uint64_t pn, size_t n, size_t p) {
  uint8_t no[12], mask[NGTCP2_HP_MASKLEN + 16];
  nonce(no, k->iv, pn);
  if (ngtcp2_crypto_encrypt(buf + h, &k->c.aead, &k->enc, buf + h, p, no, 12, buf, h)) return 0;
  if (ngtcp2_crypto_hp_mask(mask, &k->c.hp, &k->hp, buf + h - n + 4)) return 0;
  buf[0] ^= mask[0] & (buf[0] & 0x80 ? 0x0f : 0x1f);
  for (size_t i = 0; i < n; i++) buf[h - n + i] ^= mask[1 + i];
  return h + p + 16;
}
// one packet, its packet number at off: the payload's offset and length
static int unprotect(NgKeys *k, uint8_t *buf, size_t off, size_t end, int64_t largest, size_t *po, size_t *pl, uint64_t *pnr) {
  uint8_t no[12], mask[NGTCP2_HP_MASKLEN + 16];
  if (end < off + 20 || ngtcp2_crypto_hp_mask(mask, &k->c.hp, &k->hp, buf + off + 4)) return -1;
  buf[0] ^= mask[0] & (buf[0] & 0x80 ? 0x0f : 0x1f);
  size_t n = (buf[0] & 3) + 1;
  for (size_t i = 0; i < n; i++) buf[off + i] ^= mask[1 + i];
  int64_t pn = ngtcp2_pkt_adjust_pkt_num(largest, ngtcp2_get_pkt_num(buf + off, n), n);
  nonce(no, k->iv, (uint64_t)pn);
  size_t h = off + n;
  if (ngtcp2_crypto_decrypt(buf + h, &k->c.aead, &k->dec, buf + h, end - h, no, 12, buf, h)) return -1;
  *po = h; *pl = end - h - 16; *pnr = (uint64_t)pn;
  return 0;
}
void ngb_protect(uint64_t it, NgKeys *k, uint8_t *buf, const uint8_t *hdr, size_t h, size_t n, size_t p, uint64_t pn) {
  for (uint64_t i = 0; i < it; i++) { memcpy(buf, hdr, h); buf[h - 2] = (uint8_t)((pn + i) >> 8); buf[h - 1] = (uint8_t)(pn + i); ng_protect(k, buf, h, pn + i, n, p); }
}
uint64_t ngb_roundtrip(uint64_t it, NgKeys *k, uint8_t *buf, const uint8_t *hdr, size_t h, size_t n, size_t p, size_t dcid, uint64_t pn) {
  uint64_t bad = 0;
  for (uint64_t i = 0; i < it; i++) {
    memcpy(buf, hdr, h); buf[h - 2] = (uint8_t)((pn + i) >> 8); buf[h - 1] = (uint8_t)(pn + i);
    size_t t = ng_protect(k, buf, h, pn + i, n, p), po, pl; uint64_t r;
    ngtcp2_pkt_hd hd;
    if (ngtcp2_pkt_decode_hd_short(&hd, buf, t, dcid) < 0) bad++;
    bad += unprotect(k, buf, 1 + dcid, t, (int64_t)(pn + i) - 1, &po, &pl, &r) != 0 || r != pn + i || pl != p;
  }
  return bad;
}
static void initial_keys(NgKeys *k, const uint8_t *dcid, size_t n) {
  ngtcp2_cid c; ngtcp2_cid_init(&c, dcid, n);
  uint8_t rx[32], tx[32], s[32];
  ngtcp2_crypto_derive_initial_secrets(rx, tx, s, NGTCP2_PROTO_VER_V1, &c, NGTCP2_CRYPTO_SIDE_SERVER);
  keys_init(k, 1, rx, 2);
}
static void keys_done(NgKeys *k) {
  if (k->enc.native_handle) ngtcp2_crypto_aead_ctx_free(&k->enc);
  if (k->dec.native_handle) ngtcp2_crypto_aead_ctx_free(&k->dec);
  ngtcp2_crypto_cipher_ctx_free(&k->hp);
}
// both directions, as a server makes for a client's first packet
void ngb_initial_keys(uint64_t it, const uint8_t *dcid, size_t n) {
  for (uint64_t i = 0; i < it; i++) {
    NgKeys a = {0}, b = {0};
    ngtcp2_cid c; ngtcp2_cid_init(&c, dcid, n);
    uint8_t rx[32], tx[32], s[32];
    ngtcp2_crypto_derive_initial_secrets(rx, tx, s, NGTCP2_PROTO_VER_V1, &c, NGTCP2_CRYPTO_SIDE_SERVER);
    keys_init(&a, 1, rx, 2); keys_init(&b, 1, tx, 1);
    keys_done(&a); keys_done(&b);
  }
}
uint64_t ng_frames_parse(const uint8_t *b, size_t n) {
  ngtcp2_frame_decoder fd; ngtcp2_frame fr;
  uint64_t k = 0;
  while (n) {
    ngtcp2_ssize r = ngtcp2_frame_decoder_decode(&fd, &fr, b, n);
    if (r < 0) return UINT64_MAX;
    b += r; n -= (size_t)r; k++;
  }
  return k;
}
uint64_t ngb_frames_parse(uint64_t it, const uint8_t *b, size_t n) {
  uint64_t k = 0;
  for (uint64_t i = 0; i < it; i++) { k += ng_frames_parse(b, n); __asm__ volatile("" : : : "memory"); }
  return k;
}
uint64_t ngb_initial(uint64_t it, const uint8_t *pkt, size_t n, uint8_t *buf, uint64_t derive) {
  NgKeys k = {0}; uint64_t fr = 0; int have = 0;
  for (uint64_t i = 0; i < it; i++) {
    memcpy(buf, pkt, n);
    ngtcp2_pkt_hd hd;
    ngtcp2_ssize off = ngtcp2_pkt_decode_hd_long(&hd, buf, n);
    if (off < 0) return UINT64_MAX;
    if (derive || !have) { initial_keys(&k, hd.dcid.data, hd.dcid.datalen); have = 1; }
    size_t po, pl; uint64_t r;
    if (unprotect(&k, buf, (size_t)off, (size_t)off + hd.len, -1, &po, &pl, &r)) return UINT64_MAX;
    fr += ng_frames_parse(buf + po, pl);
    if (derive) keys_done(&k);
  }
  return fr;
}
// frames prepared from a payload, then written
struct NgFrames { size_t n; ngtcp2_frame f[16]; ngtcp2_frame_decoder d[16]; };
NgFrames *ng_frames(const uint8_t *b, size_t n) {
  NgFrames *x = calloc(1, sizeof *x);
  while (n) {
    ngtcp2_ssize r = ngtcp2_frame_decoder_decode(&x->d[x->n], &x->f[x->n], b, n);
    if (r < 0) return 0;
    b += r; n -= (size_t)r; x->n++;
  }
  return x;
}
size_t ng_frames_write(NgFrames *x, uint8_t *out, size_t cap) {
  size_t o = 0;
  for (size_t i = 0; i < x->n; i++) {
    ngtcp2_ssize r = ngtcp2_pkt_encode_frame(out + o, cap - o, &x->f[i]);
    if (r < 0) return 0;
    o += (size_t)r;
  }
  return o;
}
void ngb_frames_write(uint64_t it, NgFrames *x, uint8_t *out, size_t cap) {
  for (uint64_t i = 0; i < it; i++) { ng_frames_write(x, out, cap); __asm__ volatile("" : : : "memory"); }
}
// ngtcp2's varint reader takes the length from ngtcp2_get_uvarintlen, with the caller's bound check
void ngb_varints_decode(uint64_t it, const uint8_t *b, size_t n, uint64_t *out) {
  for (uint64_t i = 0; i < it; i++) {
    const uint8_t *p = b, *e = b + n; uint64_t *o = out;
    while (p < e) { if ((size_t)(e - p) < ngtcp2_get_uvarintlen(p)) break; p = ngtcp2_get_uvarint(o++, p); }
    __asm__ volatile("" : : : "memory");
  }
}
size_t ng_varints_encode(uint8_t *out, size_t cap, const uint64_t *v, size_t n) {
  uint8_t *p = out, *e = out + cap;
  for (size_t k = 0; k < n; k++) { if ((size_t)(e - p) < ngtcp2_put_uvarintlen(v[k])) return 0; p = ngtcp2_put_uvarint(p, v[k]); }
  return (size_t)(p - out);
}
void ngb_varints_encode(uint64_t it, uint8_t *out, size_t cap, const uint64_t *v, size_t n) {
  for (uint64_t i = 0; i < it; i++) { ng_varints_encode(out, cap, v, n); __asm__ volatile("" : : : "memory"); }
}

// ---- nghttp3
static nghttp3_qpack_encoder *qe; static nghttp3_qpack_decoder *qd;
static void qinit(void) {
  if (qe) return;
  nghttp3_qpack_encoder_new(&qe, 0, nghttp3_mem_default());
  nghttp3_qpack_decoder_new(&qd, 0, 0, nghttp3_mem_default());
}
size_t ng_headers_frame(const uint8_t *src, const uint32_t *f, size_t n, uint8_t *out, size_t cap) {
  qinit();
  nghttp3_nv nv[64];
  for (size_t i = 0; i < n; i++) {
    nv[i] = (nghttp3_nv){0};
    nv[i].name = src + f[4 * i]; nv[i].namelen = f[4 * i + 1] & 0x7fffffff; nv[i].value = src + f[4 * i + 2]; nv[i].valuelen = f[4 * i + 3];
  }
  static nghttp3_buf p, r, e;                 // reused, as a connection reuses its buffers
  static int once;
  if (!once) { once = 1; nghttp3_buf_init(&p); nghttp3_buf_init(&r); nghttp3_buf_init(&e); }
  p.pos = p.last = p.begin; r.pos = r.last = r.begin; e.pos = e.last = e.begin;
  if (nghttp3_qpack_encoder_encode(qe, &p, &r, &e, 0, nv, n)) return 0;
  size_t a = nghttp3_buf_len(&p), b = nghttp3_buf_len(&r);
  uint8_t *o = out;
  *o++ = 1;
  o = ngtcp2_put_uvarint(o, a + b);
  memcpy(o, p.pos, a); memcpy(o + a, r.pos, b);
  return (size_t)(o - out) + a + b;
}
size_t ng_headers_decode(const uint8_t *fr, size_t n, uint8_t *out, size_t *used) {
  qinit();
  uint64_t ty, len; const uint8_t *q = fr;
  if ((size_t)n < ngtcp2_get_uvarintlen(q)) return 0;
  q = ngtcp2_get_uvarint(&ty, q); q = ngtcp2_get_uvarint(&len, q);
  static nghttp3_qpack_stream_context *sc;
  if (!sc) nghttp3_qpack_stream_context_new(&sc, 0, nghttp3_mem_default()); else nghttp3_qpack_stream_context_reset(sc);
  size_t k = 0, o = 0;
  while (1) {
    nghttp3_qpack_nv nv; uint8_t flags = 0;
    nghttp3_ssize r = nghttp3_qpack_decoder_read_request(qd, sc, &nv, &flags, q, len, 1);
    if (r < 0) return 0;
    q += r; len -= (uint64_t)r;
    if (flags & NGHTTP3_QPACK_DECODE_FLAG_EMIT) {
      k++;
      if (out) {
        nghttp3_vec a = nghttp3_rcbuf_get_buf(nv.name), b = nghttp3_rcbuf_get_buf(nv.value);
        memcpy(out + o, a.base, a.len); o += a.len; out[o++] = '\n'; memcpy(out + o, b.base, b.len); o += b.len; out[o++] = '\n';
      }
      nghttp3_rcbuf_decref(nv.name); nghttp3_rcbuf_decref(nv.value);
    }
    if (flags & NGHTTP3_QPACK_DECODE_FLAG_FINAL) break;
  }
  if (used) *used = o;
  return k;
}
void ngb_headers_frame(uint64_t it, const uint8_t *src, const uint32_t *f, size_t n, uint8_t *out, size_t cap) {
  for (uint64_t i = 0; i < it; i++) { ng_headers_frame(src, f, n, out, cap); __asm__ volatile("" : : : "memory"); }
}
void ngb_headers_decode(uint64_t it, const uint8_t *fr, size_t n) {
  for (uint64_t i = 0; i < it; i++) { ng_headers_decode(fr, n, 0, 0); __asm__ volatile("" : : : "memory"); }
}
