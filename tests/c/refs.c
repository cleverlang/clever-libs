// The reference libraries' parses, one line each, in the form tests/refcmp.py compares:
//   "<tag> ok <records>" with each record " section:owner,type,class,ttl,rdata" (hex, names
//   uncompressed and their case kept, OPT left out), or "<tag> err".
// H: hickory-proto (bench/rust), L: ldns, K: libknot, C: c-ares (records as
// " section:,type,class,ttl,": c-ares gives names in presentation form and no raw RDATA).
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ldns/ldns.h>
#include <libknot/libknot.h>
#include <ares.h>

size_t hickory_line(const uint8_t *msg, size_t len, uint8_t *out, size_t cap);

static void hex(FILE *o, const uint8_t *b, size_t n) { for (size_t i = 0; i < n; i++) fprintf(o, "%02x", b[i]); }

static void ldns_line(const uint8_t *m, size_t n, FILE *o) {
  ldns_pkt *p = NULL;
  if (ldns_wire2pkt(&p, m, n) != LDNS_STATUS_OK) { fprintf(o, "L err\n"); if (p) ldns_pkt_free(p); return; }
  fprintf(o, "L ok");
  ldns_rr_list *secs[3] = {ldns_pkt_answer(p), ldns_pkt_authority(p), ldns_pkt_additional(p)};
  for (int s = 0; s < 3; s++) {
    for (size_t i = 0; secs[s] && i < ldns_rr_list_rr_count(secs[s]); i++) {
      ldns_rr *rr = ldns_rr_list_rr(secs[s], i);
      if (ldns_rr_get_type(rr) == LDNS_RR_TYPE_OPT) continue;
      ldns_rdf *own = ldns_rr_owner(rr);
      fprintf(o, " %d:", s + 1);
      hex(o, ldns_rdf_data(own), ldns_rdf_size(own));
      fprintf(o, ",%u,%u,%u,", (unsigned)ldns_rr_get_type(rr), (unsigned)ldns_rr_get_class(rr), (unsigned)ldns_rr_ttl(rr));
      for (size_t k = 0; k < ldns_rr_rd_count(rr); k++) {
        ldns_rdf *f = ldns_rr_rdf(rr, k);
        hex(o, ldns_rdf_data(f), ldns_rdf_size(f));
      }
    }
  }
  fprintf(o, "\n");
  ldns_pkt_free(p);
}

static void knot_line(const uint8_t *m, size_t n, FILE *o) {
  if (n > 65535) { fprintf(o, "K err\n"); return; }
  uint8_t *w = malloc(n ? n : 1);
  memcpy(w, m, n);
  knot_pkt_t *p = knot_pkt_new(w, (uint16_t)n, NULL);
  if (!p || knot_pkt_parse(p, 0) != KNOT_EOK) { fprintf(o, "K err\n"); if (p) knot_pkt_free(p); free(w); return; }
  fprintf(o, "K ok");
  for (int s = KNOT_ANSWER; s <= KNOT_ADDITIONAL; s++) {
    const knot_pktsection_t *sec = knot_pkt_section(p, s);
    for (uint16_t i = 0; i < sec->count; i++) {
      const knot_rrset_t *rr = knot_pkt_rr(sec, i);
      if (rr->type == KNOT_RRTYPE_OPT) continue;
      fprintf(o, " %d:", s - KNOT_ANSWER + 1);
      hex(o, rr->owner, knot_dname_size(rr->owner));
      fprintf(o, ",%u,%u,%u,", rr->type, rr->rclass, rr->ttl);
      knot_rdata_t *rd = rr->rrs.rdata;
      if (rr->rrs.count) hex(o, rd->data, rd->len);
    }
  }
  fprintf(o, "\n");
  knot_pkt_free(p);
  free(w);
}

static void cares_line(const uint8_t *m, size_t n, FILE *o) {
  ares_dns_record_t *rec = NULL;
  if (ares_dns_parse(m, n, 0, &rec) != ARES_SUCCESS) { fprintf(o, "C err\n"); return; }
  fprintf(o, "C ok");
  ares_dns_section_t secs[3] = {ARES_SECTION_ANSWER, ARES_SECTION_AUTHORITY, ARES_SECTION_ADDITIONAL};
  for (int s = 0; s < 3; s++) {
    for (size_t i = 0; i < ares_dns_record_rr_cnt(rec, secs[s]); i++) {
      const ares_dns_rr_t *rr = ares_dns_record_rr_get_const(rec, secs[s], i);
      if (ares_dns_rr_get_type(rr) == ARES_REC_TYPE_OPT) continue;
      /* types c-ares does not parse come back as RAW_RR, keeping the wire type */
      unsigned t = (unsigned)ares_dns_rr_get_type(rr);
      if (t == ARES_REC_TYPE_RAW_RR) t = ares_dns_rr_get_u16(rr, ARES_RR_RAW_RR_TYPE);
      fprintf(o, " %d:,%u,%u,%u,", s + 1, t, (unsigned)ares_dns_rr_get_class(rr), (unsigned)ares_dns_rr_get_ttl(rr));
    }
  }
  fprintf(o, "\n");
  ares_dns_record_destroy(rec);
}

void refs_line(const uint8_t *m, size_t n, FILE *o) {
  static uint8_t buf[1 << 20];
  hickory_line(m, n, buf, sizeof buf);
  fprintf(o, "%s\n", buf);
  ldns_line(m, n, o);
  knot_line(m, n, o);
  cares_line(m, n, o);
}
