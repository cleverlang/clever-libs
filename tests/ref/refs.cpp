#include "refs.h"
#include <google/protobuf/arena.h>
#include <google/protobuf/io/coded_stream.h>
#include <google/protobuf/io/zero_copy_stream_impl_lite.h>
#include "addressbook.pb.h"
#include "conformance.pb.h"
#include "orderbook.pb.h"
#include "telemetry.pb.h"

using namespace google::protobuf;

template <class M> static ptrdiff_t canon(const uint8_t *p, size_t n, uint8_t *out, size_t cap) {
  Arena arena;
  M *m = Arena::Create<M>(&arena);
  if (!m->ParseFromArray(p, (int)n)) return -1;
  m->DiscardUnknownFields();
  size_t sz = m->ByteSizeLong();
  if (sz > cap) return -2;
  io::ArrayOutputStream as(out, (int)cap);
  io::CodedOutputStream cs(&as);
  cs.SetSerializationDeterministic(true);
  m->SerializeWithCachedSizes(&cs);
  return cs.HadError() ? -2 : (ptrdiff_t)sz;
}

extern "C" ptrdiff_t ref_cpp(int ty, const uint8_t *p, size_t n, uint8_t *out, size_t cap) {
  switch (ty) {
  case T_TESTALL: return canon<cp::conformance::TestAll>(p, n, out, cap);
  case T_LOGBATCH: return canon<cp::telemetry::LogBatch>(p, n, out, cap);
  case T_ENVELOPE: return canon<cp::orderbook::Envelope>(p, n, out, cap);
  case T_ADDRESSBOOK: return canon<cp::addressbook::AddressBook>(p, n, out, cap);
  case T_ADDRESSBOOKLITE: return canon<cp::addressbook::AddressBookLite>(p, n, out, cap);
  default: return canon<cp::addressbook::Nothing>(p, n, out, cap);
  }
}

#define RS(n) extern "C" ptrdiff_t rs_##n##_canon(const uint8_t *, size_t, uint8_t *, size_t);
RS(testall) RS(logbatch) RS(envelope) RS(addressbook) RS(addressbooklite) RS(nothing)
extern "C" ptrdiff_t ref_prost(int ty, const uint8_t *p, size_t n, uint8_t *out, size_t cap) {
  switch (ty) {
  case T_TESTALL: return rs_testall_canon(p, n, out, cap);
  case T_LOGBATCH: return rs_logbatch_canon(p, n, out, cap);
  case T_ENVELOPE: return rs_envelope_canon(p, n, out, cap);
  case T_ADDRESSBOOK: return rs_addressbook_canon(p, n, out, cap);
  case T_ADDRESSBOOKLITE: return rs_addressbooklite_canon(p, n, out, cap);
  default: return rs_nothing_canon(p, n, out, cap);
  }
}
