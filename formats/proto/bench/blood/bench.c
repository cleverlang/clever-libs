// Clever on the workloads of the Blood suite's `proto` benchmark, with the same checksums, so
// that every program's output can be compared (bench/blood/run.sh).
//   decode FILE N          decode N times into one arena; every field is folded, as the others do
//   decode-fresh FILE N    the same, the arena allocated and freed every time
//   parse FILE N           decode and look at nothing: the codec alone (the others have no such mode)
//   encode FILE N          decode once, encode N times into one buffer
//   encode-fresh FILE N    the same, the buffer allocated and freed every time
//   roundtrip FILE N       both, N times, and the bytes compared at the end
//   verify FILE            every byte of every field folded; encode(decode(x)) == x
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "clever_proto.h"
#include "clever_proto_schemas.h"
typedef uint64_t u64;
#define FNV UINT64_C(0xcbf29ce484222325)
static inline u64 mix(u64 h, u64 v) { u64 x = h ^ v; return ((x << 13 | x >> 51) * UINT64_C(0x9e3779b97f4a7c15)) ^ (x >> 7); }
static inline u64 mixs(u64 h, const uint8_t *t, u64 span, int full) {
  const uint8_t *p = t + cp_off(span); u64 n = cp_len(span);
  h = mix(h, n);
  if (full) for (u64 i = 0; i < n; i++) h = mix(h, p[i]);
  else if (n) { h = mix(h, p[0]); h = mix(h, p[n >> 1]); h = mix(h, p[n - 1]); }
  return h;
}
#define N(r, f) cp_count((r)[f])
#define E(r, f) (a + (r)[(f) + 1])
static u64 fold(const uint8_t *t, const u64 *a, int full, u64 *nrec) {
  const u64 *b = a + 1; u64 h = FNV;
  h = mix(h, b[CP_LogBatch_batch_id]); h = mixs(h, t, b[CP_LogBatch_collector], full);
  u64 n = N(b, CP_LogBatch_records); const u64 *rs = E(b, CP_LogBatch_records);
  *nrec = n; h = mix(h, n);
  for (u64 i = 0; i < n; i++) {
    const u64 *r = a + rs[i];
    h = mix(h, r[CP_LogRecord_seq_id]); h = mix(h, r[CP_LogRecord_timestamp_ns]);
    h = mix(h, r[CP_LogRecord_clock_delta_ns]); h = mix(h, r[CP_LogRecord_trace_id_hi]);
    h = mix(h, r[CP_LogRecord_trace_id_lo]); h = mix(h, (uint32_t)r[CP_LogRecord_flags]);
    h = mix(h, (uint32_t)r[CP_LogRecord_severity]); h = mix(h, (uint32_t)r[CP_LogRecord_status_code]);
    h = mix(h, r[CP_LogRecord_sampled]); h = mixs(h, t, r[CP_LogRecord_logger], full);
    h = mixs(h, t, r[CP_LogRecord_message], full); h = mixs(h, t, r[CP_LogRecord_payload], full);
    u64 m = N(r, CP_LogRecord_buckets); const u64 *e = E(r, CP_LogRecord_buckets);
    h = mix(h, m); for (u64 k = 0; k < m; k++) h = mix(h, (uint32_t)e[k]);
    m = N(r, CP_LogRecord_metrics); e = E(r, CP_LogRecord_metrics);
    h = mix(h, m); for (u64 k = 0; k < m; k++) h = mix(h, e[k]);
    if (r[CP_LogRecord_source]) {
      const u64 *s = a + r[CP_LogRecord_source];
      h = mix(h, 1); h = mixs(h, t, s[CP_Source_service], full); h = mixs(h, t, s[CP_Source_host], full);
      h = mix(h, (uint32_t)s[CP_Source_pid]); h = mix(h, (uint32_t)s[CP_Source_port]);
      h = mixs(h, t, s[CP_Source_region], full);
    } else h = mix(h, 0);
    m = N(r, CP_LogRecord_attrs); e = E(r, CP_LogRecord_attrs); h = mix(h, m);
    for (u64 k = 0; k < m; k++) {
      const u64 *v = a + e[k];
      h = mixs(h, t, v[CP_KeyValue_key], full); h = mixs(h, t, v[CP_KeyValue_value], full);
      h = mix(h, v[CP_KeyValue_num_value]); h = mix(h, v[CP_KeyValue_is_sensitive]);
    }
    m = N(r, CP_LogRecord_tags); e = E(r, CP_LogRecord_tags); h = mix(h, m);
    for (u64 k = 0; k < m; k++) h = mixs(h, t, e[k], full);
  }
  return h;
}
static u64 foldwire(const uint8_t *p, u64 n) {
  u64 h = mix(FNV, n);
  for (u64 i = 0; i < 16; i++) { u64 w; memcpy(&w, p + i * (n - 8) / 15, 8); h = mix(h, w); }
  return h;
}
static void die(const char *s) { fprintf(stderr, "%s\n", s); exit(1); }
int main(int argc, char **argv) {
  if (argc < 3) die("usage: bench MODE FILE [N]");
  const char *mode = argv[1]; u64 it = argc > 3 ? strtoull(argv[3], 0, 10) : 1;
  FILE *f = fopen(argv[2], "rb"); if (!f) die("open");
  fseek(f, 0, SEEK_END); u64 n = (u64)ftell(f); rewind(f);
  uint8_t *t = malloc(n); if (fread(t, 1, n, f) != n) die("read");
  fclose(f);
  u64 cap = n / 2 + 64, acc = FNV, nrec = 0, used = 0; u64 *a = malloc(cap * 8);
  while (clever_proto_is_error(used = clever_proto_decode_LogBatch(t, n, a, cap))) {
    if (clever_proto_error_code(used) != 7) die("decode");
    free(a); cap *= 2; a = malloc(cap * 8);
  }
  u64 dcap = n + 32, o = 0; uint8_t *d = malloc(dcap);
  int fresh = strstr(mode, "-fresh") != 0, ps = !strcmp(mode, "parse"), dec = ps || !strncmp(mode, "decode", 6), rt = !strcmp(mode, "roundtrip"), vf = !strcmp(mode, "verify");
  if (dec && fresh) free(a);
  if (!dec && fresh) free(d);
  for (u64 i = 0; i < it; i++) {
    if (dec || rt || vf) {
      if (dec && fresh) a = malloc(cap * 8);
      if (clever_proto_is_error(clever_proto_decode_LogBatch(t, n, a, cap))) die("decode");
      if (ps) acc += a[i % 8 + 1]; else if (!rt) acc = vf ? fold(t, a, 1, &nrec) : mix(acc, fold(t, a, 0, &nrec));
      if (dec && fresh) free(a);
    }
    if (!dec) {
      if (fresh) d = malloc(dcap);
      o = clever_proto_encode_LogBatch(d, dcap, t, n, a, cap, 1);
      if (clever_proto_is_error(o)) die("encode");
      if (!vf) acc = mix(acc, foldwire(d + o, dcap - o));
      if ((rt || vf) && i + 1 == it && (dcap - o != n || memcmp(d + o, t, n))) die("roundtrip mismatch");
      if (fresh) free(d);
    }
  }
  printf("ok mode=%s records=%llu bytes=%llu words=%llu checksum=%016llx\n", mode, (unsigned long long)nrec, (unsigned long long)n, (unsigned long long)used, (unsigned long long)acc);
  return 0;
}
