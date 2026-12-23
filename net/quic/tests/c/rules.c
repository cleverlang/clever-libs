// The rules the RFCs state, one by one: inputs written by hand, with the answer each must get.
#include "util.h"
static uint64_t recs[8 * 64], rg[256], stop[4], rec[8], set[64], used[2];
static uint32_t fl[256];
static uint8_t out[4096];
static uint64_t fr(const char *hex, uint64_t pt) { Hex h = hex_of(hex); uint64_t r = quic_frames_decode(h.p, h.n, pt, recs, 8 * 64, rg, 256, stop); free(h.p); return r; }
static uint64_t hp(const char *hex, uint64_t dcid) { static uint64_t h[12]; Hex x = hex_of(hex); uint64_t r = quic_header_parse(x.p, x.n, dcid, h); free(x.p); return r; }
static uint64_t qp(const char *hex, uint64_t flags) { Hex x = hex_of(hex); uint64_t r = quic_qpack_decode(x.p, x.n, out, sizeof out, fl, 256, flags, used); free(x.p); return r; }
static uint64_t h3(const char *hex, uint64_t st) { Hex x = hex_of(hex); uint64_t r = quic_h3_decode(x.p, x.n, 0, st, rec, set, 64); free(x.p); return r; }
enum { I = 0, Z = 1, H = 2, R1 = 5 };
#define OKF(s, pt, n) CHECK(fr(s, pt) == (n))
#define BAD(s, pt, e) CHECK(fr(s, pt) == (e))

// A shortest varint, written the slow way, and a check of the paths that take four at a time
static size_t vi1(uint8_t *o, uint64_t v) {
  size_t n = v < 64 ? 1 : v < 16384 ? 2 : v < 1073741824 ? 4 : 8, lg = n == 1 ? 0 : n == 2 ? 1 : n == 4 ? 2 : 3;
  for (size_t i = 0; i < n; i++) o[i] = (uint8_t)(v >> (8 * (n - 1 - i)));
  o[0] |= (uint8_t)(lg << 6); return n;
}
static void fours(void) {
  static const uint64_t edge[] = {0, 63, 64, 65, 16383, 16384, 1073741823, 1073741824, (1ull << 62) - 1};
  uint64_t v[12], w[12]; uint8_t e[256];
  for (int at = 0; at < 12; at++) {
    for (int k = 0; k < 9; k++) {
      size_t n = 0; for (int i = 0; i < 12; i++) { v[i] = i == at ? edge[k] : (uint64_t)i; n += vi1(e + n, v[i]); }
      CHECK(quic_varints_encode(out, sizeof out, v, 12) == n && !memcmp(out, e, n)); CHECK(quic_varints_encode(out, n, v, 12) == n && !memcmp(out, e, n));
      CHECK(ISERR(quic_varints_encode(out, n - 1, v, 12)));
      CHECK(quic_varints_decode(e, n, w, 12) == 12 && !memcmp(v, w, sizeof v)); CHECK(quic_varints_decode(e, n - 1, w, 12) == (v[11] < 64 ? 11 : E_TRUNCATED));
    }
    v[at] = 1ull << 62; CHECK(ISERR(quic_varints_encode(out, sizeof out, v, 12))); v[at] = ~0ull; CHECK(ISERR(quic_varints_encode(out, sizeof out, v, 12)));
  }
  // an ACK of 10 ranges: fields 0 .. 18 are first length, then gap and length of each; one is at an edge,
  // the others small or all 0
  for (int z = 0; z < 2; z++) for (int at = 0; at < 19; at++) for (int k = 0; k < 6; k++) {
    uint64_t r[8] = {2, 100000, 0, 10}, hi = 100000, f[19]; size_t n = 0;
    for (int i = 0; i < 19; i++) f[i] = i == at ? edge[k] : z ? 0 : (uint64_t)(i % 5);
    e[n++] = 2; n += vi1(e + n, 100000); n += vi1(e + n, 0); n += vi1(e + n, 9); for (int i = 0; i < 19; i++) n += vi1(e + n, f[i]);
    int neg = 0; for (int i = 0; i < 10; i++) { if (i) { if (rg[2 * i - 2] < f[2 * i - 1] + 2) { neg = 1; break; } hi = rg[2 * i - 2] - f[2 * i - 1] - 2; }
      if (hi < f[2 * i]) { neg = 1; break; } rg[2 * i + 1] = hi; rg[2 * i] = hi - f[2 * i]; }
    if (neg) { CHECK(0); continue; }
    uint64_t want[20]; memcpy(want, rg, sizeof want);
    CHECK(quic_frames_encode(out, sizeof out, r, 8, 1, e, 0, want, 20) == n && !memcmp(out, e, n));
    memset(rg, 0, sizeof rg); CHECK(quic_frames_decode(e, n, R1, recs, 8 * 64, rg, 256, stop) == 1 && recs[3] == 10 && !memcmp(rg, want, sizeof want));
    CHECK(ISERR(quic_frames_decode(e, n - 1, R1, recs, 8 * 64, rg, 256, stop)));
  }
}

int main(void) {
  fours();
  // RFC 9000 A.1, the sample varints, and the two-byte 37
  uint64_t v[5]; Hex x = hex_of("c2197c5eff14e88c9d7f3e7d7bbd25" "4025");
  CHECK(quic_varints_decode(x.p, x.n, v, 5) == 5 && v[0] == 151288809941952652ull && v[1] == 494878333 && v[2] == 15293 && v[3] == 37 && v[4] == 37);
  CHECK(quic_varints_decode(x.p, 7, v, 4) == E_TRUNCATED); CHECK(quic_varints_decode(x.p, x.n, v, 4) == E_SPACE);
  // 12.4: no frame at all, an unknown type, a type not in its shortest form
  BAD("", R1, E_PROTOCOL); BAD("21", R1, E_FRAME); BAD("4021", R1, E_FRAME); BAD("4001", R1, E_PROTOCOL); BAD("8000001e", R1, E_PROTOCOL); BAD("40", R1, E_FRAME);
  // 12.4, table 3: every type in every packet type
  static const char *one[31] = {"00", "01", "0205000000", "0305000000010203", "04010203", "050102", "060001aa", "0701aa", "0801aa", "0901aa", "0a0101aa", "0b0101aa", "0c0101aa", "0d0101aa",
    "0e010101aa", "0f010101aa", "1005", "110105", "1205", "1305", "1405", "150105", "1605", "1705", "18050001aa000102030405060708090a0b0c0d0e0f", "1905", "1a0102030405060708", "1b0102030405060708",
    "1c010001aa", "1d0101aa", "1e"};
  for (int t = 0; t < 31; t++) {
    int ih = t <= 3 || t == 6 || t == 0x1c, z = !(t == 2 || t == 3 || t == 6 || t == 7 || t == 0x19 || t == 0x1b || t == 0x1e);
    CHECK(fr(one[t], R1) == 1); CHECK(recs[0] == (uint64_t)t);
    CHECK(fr(one[t], I) == (ih ? 1 : E_PROTOCOL)); CHECK(fr(one[t], H) == (ih ? 1 : E_PROTOCOL)); CHECK(fr(one[t], Z) == (z ? 1 : E_PROTOCOL));
    CHECK(fr(one[t], 3) == E_PROTOCOL && fr(one[t], 4) == E_PROTOCOL);
    // ack-eliciting (RFC 9002 section 2): all but ACK, PADDING, CONNECTION_CLOSE
    fr(one[t], R1); CHECK(stop[2] == !(t == 0 || t == 2 || t == 3 || t == 0x1c || t == 0x1d));
    // cut anywhere, it is malformed (a run of PADDING and a STREAM without a length only get shorter)
    size_t n = strlen(one[t]) / 2; char c[128];
    for (size_t k = 1; k < n; k++) { strcpy(c, one[t]); c[2 * k] = 0; uint64_t r = fr(c, R1); CHECK(r == E_FRAME || ((t & ~5) == 8 && k == n - 1 && r == 1)); }
  }
  // 19.3.1: ranges may not go below zero; each is apart from the one before
  OKF("020a00000a", R1, 1); CHECK(rg[0] == 0 && rg[1] == 10); BAD("020a00000b", R1, E_FRAME);
  OKF("020a0001020303", R1, 1); CHECK(recs[3] == 2 && rg[0] == 8 && rg[1] == 10 && rg[2] == 0 && rg[3] == 3);   // gap 3: largest 8 - 3 - 2
  BAD("020a0001020304", R1, E_FRAME); BAD("020a0001020700", R1, E_FRAME); OKF("020a0001020600", R1, 1); CHECK(rg[2] == 0 && rg[3] == 0);
  BAD("020a00020203", R1, E_FRAME); BAD("020a00bfffffff02", R1, E_FRAME);
  // 19.8, 19.6: a stream's and the crypto data's end may not pass 2^62 - 1
  BAD("0e01ffffffffffffffff01aa", R1, E_FRAME); OKF("0e01fffffffffffffffe01aa", R1, 1); OKF("0e01ffffffffffffffff00", R1, 1);
  BAD("06ffffffffffffffff01aa", I, E_FRAME); OKF("06fffffffffffffffe01aa", I, 1);
  // a STREAM without a length takes the rest
  OKF("0c0405aabbcc01", R1, 1); CHECK(recs[1] == 4 && recs[2] == 5 && recs[3] == 3 && recs[4] == 4); OKF("09040102", R1, 1); CHECK(recs[5] == 1 && recs[4] == 2);
  // 19.7: an empty token
  BAD("0700", R1, E_FRAME);
  // 19.11, 19.14: at most 2^60 streams
  OKF("12d000000000000000", R1, 1); BAD("12d000000000000001", R1, E_FRAME); BAD("13d000000000000001", R1, E_FRAME); BAD("16d000000000000001", R1, E_FRAME); BAD("17d000000000000001", R1, E_FRAME);
  // 19.15: retire prior to at most the sequence; 1 .. 20 bytes of connection ID
  BAD("18010201aa000102030405060708090a0b0c0d0e0f", R1, E_FRAME); OKF("18020201aa000102030405060708090a0b0c0d0e0f", R1, 1);
  BAD("18020100" "000102030405060708090a0b0c0d0e0f", R1, E_FRAME);
  BAD("18020115" "000102030405060708090a0b0c0d0e0f0011223344" "000102030405060708090a0b0c0d0e0f", R1, E_FRAME);
  OKF("18020114" "000102030405060708090a0b0c0d0e0f00112233" "000102030405060708090a0b0c0d0e0f", R1, 1);
  // 17.2, 17.3: fixed bit, connection ID lengths, lengths that fit, a sample
  CHECK(hp("40" "0102030405060708", 4) == 0); CHECK(hp("00" "0102030405060708", 4) == E_PACKET); CHECK(hp("4001", 4) == E_TRUNCATED); CHECK(hp("40", 21) == E_ARG);
  #define P20 "000000000000000000000000000000000000000000"
  CHECK(hp("e000000001" "00" "00" "15" P20, 0) == 0); CHECK(hp("a000000001" "00" "00" "15" P20, 0) == E_PACKET); CHECK(hp("e000000001" "00" "00" "16" P20, 0) == E_TRUNCATED);
  CHECK(hp("e000000001" "00" "00" "13" P20, 0) == E_PACKET);                       // no room for a sample
  #define C20 "0102030405060708090a0b0c0d0e0f1011121314"
  CHECK(hp("e000000001" "14" C20 "14" C20 "15" P20, 0) == 0); CHECK(hp("e000000001" "15" C20 "15" "00" "15" P20, 0) == E_PACKET); CHECK(hp("e000000001" "00" "15" C20 "15" "15" P20, 0) == E_PACKET);
  CHECK(hp("c000000001" "00" "00" "03aabbcc" "15" P20, 0) == 0); CHECK(hp("c000000001" "00" "00" "7fff" "15" P20, 0) == E_TRUNCATED);
  CHECK(hp("c0000000ff" "15" C20 "15" "00" "00", 0) == E_VERSION);                 // RFC 8999: another version's CIDs may be longer
  CHECK(hp("8000000000" "00" "00" "00000001", 0) == 0); CHECK(hp("8000000000" "00" "00", 0) == E_PACKET); CHECK(hp("8000000000" "00" "00" "000000010a", 0) == E_PACKET);
  CHECK(hp("f000000001" "00" "00" "aa" "000102030405060708090a0b0c0d0e0f", 0) == 0); CHECK(hp("f000000001" "00" "00" "000102030405060708090a0b0c0d0e", 0) == E_TRUNCATED);
  // Version Negotiation out and back; Retry needs a token
  { uint8_t d[200] = {1}, o[600]; uint32_t ver[2] = {0x1a2a3a4a, 1}; uint64_t h[12];
    uint64_t n = quic_version_negotiation(o, sizeof o, d, 200, d, 3, ver, 2, 0xff);
    CHECK(n == 5 + 1 + 200 + 1 + 3 + 8 && o[0] == 0xff && quic_header_parse(o, n, 0, h) == 0 && h[0] == 4 && h[3] == 200 && h[5] == 3 && h[9] == 2 && h[8] == n - 8);
    CHECK(!memcmp(o + n - 8, "\x1a\x2a\x3a\x4a\0\0\0\1", 8)); CHECK(quic_version_negotiation(o, n - 1, d, 200, d, 3, ver, 2, 0) == E_SPACE && quic_version_negotiation(o, 600, d, 200, d, 3, ver, 0, 0) == E_ARG);
    CHECK(quic_retry(o, 600, d, 8, d, 8, d, 8, d, 0, 0) == E_ARG && quic_retry(o, 600, d, 8, d, 21, d, 8, d, 3, 0) == E_ARG); }
  // RFC 9000 §17.1, erratum 9281. The window must exceed twice the distance.
  CHECK(quic_pn_len(126, NO_PN) == 1 && quic_pn_len(127, NO_PN) == 2);
  for (unsigned i = 1; i <= 4; i++) {
    uint64_t edge = 1000 + (1ull << (8*i - 1));
    CHECK(quic_pn_len(edge - 1, 1000) == i);
    CHECK(quic_pn_len(edge, 1000) == (i == 4 ? 0 : i + 1));
  }
  // reserved bits, authentic: a protocol violation (17.2, 17.3.1)
  for (int alg = 1; alg <= 2; alg++) {
    static uint64_t ks[KS]; uint8_t s[32] = {9}, hd[64], pk[256], pt[64]; uint64_t r4[4];
    quic_keys_install(ks, alg, s);
    uint64_t n = quic_short_header(hd, 64, s, 4, 0, 0, 7, 1); hd[0] |= 0x08;
    uint64_t t = quic_protect(ks, alg, pk, 256, hd, n, 7, s, 10); CHECK(quic_unprotect(ks, alg, pt, 64, pk, t, 5, 6, r4) == E_PROTOCOL);
    n = quic_long_header(hd, 64, 2, s, 4, s, 4, 0, 0, 10, 7, 1, 0); hd[0] |= 0x04;
    t = quic_protect(ks, alg, pk, 256, hd, n, 7, s, 10); CHECK(quic_unprotect(ks, alg, pt, 64, pk, t, n - 1, 6, r4) == E_PROTOCOL);
    // the payload must reach the sample (RFC 9001 section 5.4.2)
    n = quic_short_header(hd, 64, s, 4, 0, 0, 7, 1);
    CHECK(quic_protect(ks, alg, pk, 256, hd, n, 7, s, 2) == E_ARG); CHECK(quic_protect(ks, alg, pk, 256, hd, n, 7, s, 3) == n + 19);
  }
  // RFC 9204: C.1's section (literal with name reference, :path = /index.html), raw and with N
  CHECK(qp("0000510b2f696e6465782e68746d6c", 1) == 1 && fl[1] == 5 && fl[3] == 11 && !memcmp(out, ":path/index.html", 16));
  CHECK(qp("0000710b2f696e6465782e68746d6c", 0) == 1 && fl[1] == (0x80000000u | 5));
  // Required Insert Count, Base, dynamic and post-base references: there is no dynamic table
  CHECK(qp("0200", 0) == E_QPACK_DYNAMIC && qp("00", 0) == E_QPACK && qp("", 0) == E_QPACK && qp("0080", 0) == E_QPACK && qp("0005", 0) == 0);
  CHECK(qp("000080", 0) == E_QPACK_DYNAMIC && qp("00004000", 0) == E_QPACK_DYNAMIC && qp("000010", 0) == E_QPACK_DYNAMIC && qp("000000", 0) == E_QPACK_DYNAMIC);
  // static indexes 0 .. 98
  CHECK(qp("0000ff23", 0) == 1 && fl[1] == 15 && fl[3] == 10 && !memcmp(out, "x-frame-optionssameorigin", 25)); CHECK(qp("0000ff24", 0) == E_QPACK); CHECK(qp("00005f5400", 0) == E_QPACK);
  CHECK(qp("0000ff", 0) == E_QPACK && qp("0000ff80", 0) == E_QPACK);
  // an integer of 62 bits is read (Delta Base), one of 63 is not
  CHECK(qp("007f80ffffffffffffff3f", 0) == 0); CHECK(qp("007f80ffffffffffffffff7f", 0) == E_QPACK);
  // Huffman (RFC 7541 5.2): 'a' is 00011; padding of ones, shorter than 8 bits; EOS not allowed
  CHECK(qp("0000" "51" "811f", 0) == 1 && fl[3] == 1 && out[5] == 'a'); CHECK(qp("0000" "51" "8118", 0) == E_QPACK); CHECK(qp("0000" "51" "821fff", 0) == E_QPACK);
  CHECK(qp("0000" "51" "84ffffffff", 0) == E_QPACK); CHECK(qp("0000" "51" "80", 0) == 1);
  // RFC 9114 4.2: field names and values
  CHECK(qp("000021" "61" "0162", 1) == 1 && qp("000021" "41" "0162", 1) == E_QPACK_FIELD && qp("000021" "20" "0162", 1) == E_QPACK_FIELD && qp("000020" "0162", 1) == E_QPACK_FIELD);
  CHECK(qp("000021" "61" "010a", 1) == E_QPACK_FIELD && qp("000021" "61" "0100", 1) == E_QPACK_FIELD && qp("000021" "61" "022062", 1) == E_QPACK_FIELD && qp("000021" "61" "026209", 1) == E_QPACK_FIELD && qp("000021" "61" "03622062", 1) == 1);
  CHECK(qp("000021" "3a" "0162", 1) == E_QPACK_FIELD && qp("000022" "3a61" "0162", 1) == 1);
  static const char *conn[] = {"connection", "keep-alive", "proxy-connection", "transfer-encoding", "upgrade", "connectiox", "keep-alivf", "proxy-connectioo", "transfer-encodinh", "upgradf", "te", "td"};
  for (int k = 0; k < 12; k++) {
    uint8_t b[64] = {0, 0}; size_t n = strlen(conn[k]), o = 2;
    if (n < 7) b[o++] = (uint8_t)(0x20 | n); else { b[o++] = 0x27; b[o++] = (uint8_t)(n - 7); }
    memcpy(b + o, conn[k], n); o += n; b[o++] = 8; memcpy(b + o, k == 10 ? "trailers" : "xxxxxxxx", 8); o += 8;
    CHECK(quic_qpack_decode(b, o, out, sizeof out, fl, 256, 1, used) == (k < 5 ? E_QPACK_FIELD : 1));
    if (k == 10) { b[o - 1] = 'z'; CHECK(quic_qpack_decode(b, o, out, sizeof out, fl, 256, 1, used) == E_QPACK_FIELD); }
  }
  // RFC 9114 section 7: frames and streams. 0 request, 1 push, 2 control's first, 3 control
  CHECK(h3("000161", 0) == 3 && h3("000161", 1) == 3 && h3("000161", 3) == E_H3_UNEXPECTED && h3("010161", 3) == E_H3_UNEXPECTED && h3("000161", 2) == E_H3_MISSING_SETTINGS);
  CHECK(h3("0400", 2) == 2 && h3("0400", 3) == E_H3_UNEXPECTED && h3("0400", 0) == E_H3_UNEXPECTED);
  CHECK(h3("070104", 3) == 3 && rec[3] == 4 && h3("070104", 0) == E_H3_UNEXPECTED && h3("0702040a", 3) == E_H3_FRAME && h3("0700", 3) == E_H3_FRAME && h3("070140", 3) == E_H3_FRAME);
  CHECK(h3("030104", 3) == 3 && h3("0d0104", 3) == 3 && h3("0d0104", 1) == E_H3_UNEXPECTED);
  CHECK(h3("05020461", 0) == 4 && rec[3] == 4 && rec[5] == 3 && rec[6] == 1 && h3("05020461", 1) == E_H3_UNEXPECTED);
  CHECK(h3("0200", 3) == E_H3_UNEXPECTED && h3("0600", 0) == E_H3_UNEXPECTED && h3("0800", 0) == E_H3_UNEXPECTED && h3("0900", 3) == E_H3_UNEXPECTED);
  CHECK(h3("2101aa", 0) == 3 && h3("2101aa", 3) == 3 && h3("2101aa", 2) == E_H3_MISSING_SETTINGS);      // unknown types pass, but not first
  CHECK(h3("0005", 0) == E_TRUNCATED && rec[2] == 5); CHECK(h3("00", 0) == E_TRUNCATED && h3("", 0) == E_TRUNCATED);
  CHECK(h3("0404" "0124" "0600", 2) == 6 && rec[4] == 2 && set[0] == 1 && set[1] == 0x24 && set[2] == 6);
  CHECK(h3("0404" "01010102", 2) == E_H3_SETTINGS); for (int k = 2; k <= 5; k++) { char s[16]; snprintf(s, 16, "0402%02x01", k); CHECK(h3(s, 2) == E_H3_SETTINGS); }
  CHECK(h3("040101", 2) == E_H3_FRAME && h3("04020140", 2) == E_H3_FRAME);
  return done("rules");
}
