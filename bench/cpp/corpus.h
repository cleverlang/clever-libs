// The benchmark messages, built with the C++ classes from a fixed seed.
#pragma once
#include <random>
#include <string>
#include "addressbook.pb.h"
#include "orderbook.pb.h"
#include "telemetry.pb.h"

struct Rng {
  std::mt19937_64 g;
  explicit Rng(uint64_t s) : g(s) {}
  uint64_t u(uint64_t n) { return g() % n; }
  bool p(int pct) { return (int)u(100) < pct; }
  std::string bytes(size_t n) { std::string s; while (n--) s.push_back((char)g()); return s; }
  template <size_t N> const char *pick(const char *const (&a)[N]) { return a[u(N)]; }
};

static const char *const KEYS[] = {"http.method", "http.status_code", "http.url", "net.peer.ip", "net.peer.port", "db.system", "db.statement",
  "service.name", "service.version", "host.name", "k8s.pod.name", "k8s.namespace", "rpc.service", "rpc.method", "thread.id", "enduser.id", "region", "retry"};
static const char *const VALS[] = {"GET", "POST", "/api/v1/users/12345/orders", "10.21.8.43", "postgresql", "SELECT * FROM orders WHERE id = $1",
  "checkout-service", "2.14.0-rc.3", "ip-10-0-12-7.ec2.internal", "checkout-7d9f8b6c5-x2x9z", "production", "grpc.health.v1.Health", "us-east-1", "Zürich", "東京リージョン"};
static const char *const NAMES[] = {"Ada Lovelace", "Grace Hopper", "Søren Kierkegaard", "José García", "李小龙", "Владимир Набоков", "Alan Turing", "Katherine Johnson", "Jürgen Müller", "渡辺 健", "Emmy Noether", "😀 Emoji Person"};
static const char *const STREETS[] = {"1600 Amphitheatre Parkway", "Bahnhofstraße 12", "東京都千代田区丸の内1-1", "221B Baker Street", "Champs-Élysées 101", "350 Fifth Avenue"};
static const char *const CITIES[] = {"Mountain View", "Zürich", "東京", "London", "Paris", "New York", "São Paulo"};
static const char *const WORDS[] = {"distributed", "systems", "engineer", "with", "a", "passion", "for", "compilers", "and", "coffee", "naïve", "café", "in", "Zürich", "writing", "the", "protocol", "buffers"};

inline void any(Rng &r, cp::telemetry::AnyValue *v, int depth = 0) {
  switch (r.u(depth < 2 ? 12 : 9)) {
  case 0: case 1: case 2: case 3: v->set_string_value(r.pick(VALS)); break;
  case 4: case 5: v->set_int_value(r.p(80) ? (int64_t)r.u(70000) : -(int64_t)r.u(100)); break;
  case 6: v->set_bool_value(r.p(50)); break;
  case 7: v->set_double_value((double)r.u(1000000) / 997.0); break;
  case 8: v->set_bytes_value(r.bytes(8)); break;
  case 9: case 10: { auto *l = v->mutable_array_value(); for (int i = 0, n = 1 + (int)r.u(3); i < n; i++) any(r, l->add_values(), depth + 1); break; }
  default: { auto *l = v->mutable_kvlist_value(); for (int i = 0, n = 1 + (int)r.u(3); i < n; i++) { auto *k = l->add_values(); k->set_key(r.pick(KEYS)); any(r, k->mutable_value(), depth + 1); } }
  }
}
template <class M> void attrs(Rng &r, M *m, int n) { for (int i = 0; i < n; i++) { auto *k = m->add_attributes(); k->set_key(r.pick(KEYS)); any(r, k->mutable_value()); } }

inline std::string telemetry(size_t target, uint64_t seed) {
  Rng r(seed);
  cp::telemetry::LogBatch b;
  attrs(r, b.mutable_resource(), target < 2000 ? 2 : 6);
  b.set_schema_url("https://opentelemetry.io/schemas/1.24.0");
  uint64_t t = 1795000000000000000ull;
  cp::telemetry::ScopeBatch *s = nullptr;
  for (int i = 0; b.ByteSizeLong() < target; i++) {
    if (!s || i % 24 == 0) { s = b.add_scopes(); s->mutable_scope()->set_name("github.com/acme/instrumentation"); s->mutable_scope()->set_version("0.49.1"); }
    t += r.u(5000000);
    switch (r.u(10)) {
    case 0: case 1: case 2: case 3: case 4: {
      auto *p = s->add_spans();
      p->set_trace_id(r.bytes(16)); p->set_span_id(r.bytes(8)); if (r.p(70)) p->set_parent_span_id(r.bytes(8));
      p->set_name(r.p(50) ? "GET /api/v1/users/{id}/orders" : "orders.OrderService/PlaceOrder");
      p->set_kind((cp::telemetry::SpanKind)r.u(6)); p->set_start_time_unix_nano(t); p->set_end_time_unix_nano(t + r.u(90000000));
      attrs(r, p, target < 2000 ? 1 : 2 + (int)r.u(6));
      for (int k = 0, n = (int)r.u(3); k < n; k++) { auto *e = p->add_events(); e->set_time_unix_nano(t + r.u(1000000)); e->set_name("exception"); if (r.p(50)) attrs(r, e, 1); }
      if (r.p(30)) { p->mutable_status()->set_code(cp::telemetry::Status::STATUS_CODE_ERROR); p->mutable_status()->set_message("deadline exceeded"); }
      p->set_flags(1);
      break; }
    case 5: case 6: case 7: {
      auto *l = s->add_logs();
      l->set_time_unix_nano(t); l->set_observed_time_unix_nano(t + 1000); l->set_severity_number((int)(1 + r.u(24))); l->set_severity_text(r.p(50) ? "INFO" : "ERROR");
      any(r, l->mutable_body()); attrs(r, l, 1 + (int)r.u(3)); l->set_trace_id(r.bytes(16)); l->set_span_id(r.bytes(8));
      break; }
    default: {
      auto *h = s->add_histograms();
      h->set_name("http.server.duration"); h->set_start_time_unix_nano(t); h->set_time_unix_nano(t + 60000000000ull); h->set_count(r.u(100000)); h->set_sum((double)r.u(1000000) / 7.0);
      for (int k = 0; k < 12; k++) h->add_bucket_counts(r.u(1 << r.u(20)));
      for (int k = 0; k < 11; k++) h->add_explicit_bounds(k * 5.0);
      for (int k = 0; k < 4; k++) h->add_exemplars((float)r.u(1000) / 3.0f);
      h->set_scale(-(int)r.u(8)); for (int k = 0; k < 6; k++) h->add_tags((int)r.u(300));
    } }
  }
  return b.SerializeAsString();
}

inline std::string envelope(size_t target, uint64_t seed) {
  Rng r(seed);
  cp::orderbook::Envelope e;
  e.set_request_id(r.g() >> 8); e.set_sent_at(1795000000000000000ull + r.u(1000000000)); e.set_method("/exchange.v1.MarketData/StreamDeltas"); e.set_code(0);
  e.set_clock_skew(-(int64_t)r.u(100000));
  bool small = target < 2000;
  auto *d = e.mutable_deltas();
  d->set_instrument_id((uint32_t)r.u(100000)); d->set_base_price(r.g() >> 12);
  auto delta = [&] { int bits = (int)r.u(28); int64_t v = (int64_t)r.u(1ull << bits); return r.p(50) ? v : -v; };
  for (int i = 0; e.ByteSizeLong() < target * 8 / 10; i++) {
    d->add_price_deltas(delta()); d->add_quantities(r.u(1ull << r.u(30))); d->add_order_ids(r.g() >> 4);
    d->add_queue_shifts((int)delta() % 1000); d->add_flags((uint32_t)r.g()); d->add_sides((cp::orderbook::Side)(1 + r.u(2)));
  }
  for (int i = 0; i < (small ? 2 : 160); i++) {
    auto *o = e.add_orders();
    o->set_order_id(r.g() >> 4); o->set_side((cp::orderbook::Side)(1 + r.u(2))); o->set_price_delta(delta()); o->set_quantity(r.u(1000000)); o->set_timestamp(1795000000000000000ull + r.u(1000000000)); o->set_queue_shift((int)(delta() % 500));
  }
  e.set_payload(r.bytes(small ? 24 : 4096));
  return e.SerializeAsString();
}

inline std::string addressbook(size_t target, uint64_t seed) {
  Rng r(seed);
  cp::addressbook::AddressBook b;
  b.set_owner("directory-service"); b.set_revision(r.u(1000000));
  auto addr = [&](cp::addressbook::Address *a) { a->set_street(r.pick(STREETS)); a->set_city(r.pick(CITIES)); a->set_region(r.p(50) ? "CA" : "ZH"); a->set_postal_code(std::to_string(10000 + r.u(89999))); a->set_country(r.p(50) ? "US" : "CH"); a->set_lat_e7((int)r.u(1800000000) - 900000000); a->set_lon_e7((int)r.u(1800000000) - 900000000); };
  while (b.ByteSizeLong() < target) {
    auto *p = b.add_people();
    p->set_name(r.pick(NAMES)); p->set_id((int)r.u(10000000)); p->set_email("user" + std::to_string(r.u(100000)) + "@example.com");
    for (int i = 0, n = 1 + (int)r.u(3); i < n; i++) { auto *q = p->add_phones(); q->set_number("+1-555-" + std::to_string(1000000 + r.u(8999999))); q->set_type((cp::addressbook::Person::PhoneType)r.u(3)); }
    p->mutable_last_updated()->set_seconds(1795000000 + (int64_t)r.u(1000000)); p->mutable_last_updated()->set_nanos((int)r.u(1000000000));
    addr(p->mutable_home()); if (r.p(60)) addr(p->mutable_work());
    for (int i = 0, n = (int)r.u(5); i < n; i++) p->add_tags(r.pick(WORDS));
    if (r.p(40)) p->set_nickname(r.pick(WORDS));
    p->set_verified(r.p(50)); if (r.p(30)) p->set_avatar(r.bytes(32));
    std::string bio; for (int i = 0, n = 6 + (int)r.u(20); i < n; i++) { if (i) bio += ' '; bio += r.pick(WORDS); }
    p->set_bio(bio);
  }
  return b.SerializeAsString();
}
