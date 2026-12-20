// The fields of a decoded message, compared one by one: a Clever arena (by the layout the
// schema compiler printed, out/layout.inc) against a C++ message (by reflection).
#pragma once
#include <google/protobuf/descriptor.h>
#include <google/protobuf/message.h>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>

struct Layout { uint32_t off, casew, has; };
inline const std::map<std::pair<std::string, int>, Layout> &layouts() {
  static const std::map<std::pair<std::string, int>, Layout> m = {
#define X(msg, num, off, casew, has) {{msg, num}, {off, casew, has}},
#include "layout.inc"
#undef X
  };
  return m;
}

struct Fields {
  const uint64_t *a; uint64_t words; const uint8_t *b; size_t n;
  size_t compared = 0;
  std::string err;
  using FD = google::protobuf::FieldDescriptor;

  bool fail(const FD *f, const char *why) { if (err.empty()) err = std::string(f->full_name()) + ": " + why; return false; }

  // element word `w` against element i of the field (i < 0: singular)
  bool elem(const google::protobuf::Message &m, const FD *f, uint64_t w, int i) {
    auto *r = m.GetReflection();
    compared++;
    auto eq = [&](uint64_t x) { return w == x ? true : fail(f, "value"); };
    auto fb = [](float x) { uint32_t u; memcpy(&u, &x, 4); return (uint64_t)u; };
    auto db = [](double x) { uint64_t u; memcpy(&u, &x, 8); return u; };
#define GET(T) (i < 0 ? r->Get##T(m, f) : r->GetRepeated##T(m, f, i))
    switch (f->cpp_type()) {
    case FD::CPPTYPE_INT32: return eq((uint32_t)GET(Int32));
    case FD::CPPTYPE_UINT32: return eq(GET(UInt32));
    case FD::CPPTYPE_INT64: return eq((uint64_t)GET(Int64));
    case FD::CPPTYPE_UINT64: return eq(GET(UInt64));
    case FD::CPPTYPE_BOOL: return eq(GET(Bool));
    case FD::CPPTYPE_FLOAT: return eq(fb(GET(Float)));
    case FD::CPPTYPE_DOUBLE: return eq(db(GET(Double)));
    case FD::CPPTYPE_ENUM: return eq((uint32_t)GET(EnumValue));
    case FD::CPPTYPE_STRING: {
      std::string s = GET(String);
      uint64_t off = (uint32_t)w, len = w >> 32;
      if (off > n || len > n - off) return fail(f, "span outside the input");
      return s.size() == len && memcmp(s.data(), b + off, len) == 0 ? true : fail(f, "string");
    }
    case FD::CPPTYPE_MESSAGE: return msg(GET(Message), w);
    }
#undef GET
    return false;
  }

  bool msg(const google::protobuf::Message &m, uint64_t rec) {
    auto *d = m.GetDescriptor();
    auto *r = m.GetReflection();
    for (int k = 0; k < d->field_count(); k++) {
      const FD *f = d->field(k);
      Layout l = layouts().at({std::string(d->full_name()), f->number()});
      if (rec + l.off >= words) return fail(f, "record outside the arena");
      uint64_t w = a[rec + l.off];
      if (f->is_repeated()) {
        uint32_t c = (uint32_t)w;
        uint64_t at = a[rec + l.off + 1];
        if ((int)c != r->FieldSize(m, f)) return fail(f, "count");
        if (c && (at > words || c > words - at)) return fail(f, "array outside the arena");
        for (uint32_t i = 0; i < c; i++) if (!elem(m, f, a[at + i], (int)i)) return false;
        continue;
      }
      bool has;
      if (l.casew) has = a[rec + l.casew - 1] == (uint64_t)f->number();
      else if (l.has) has = a[rec + (l.has - 1) / 64] >> ((l.has - 1) % 64) & 1;
      else if (f->cpp_type() == FD::CPPTYPE_MESSAGE) has = w != 0;
      else if (f->cpp_type() == FD::CPPTYPE_STRING) has = (w >> 32) != 0;
      else has = w != 0;
      if (has != r->HasField(m, f)) return fail(f, "presence");
      if (has && !elem(m, f, w, -1)) return false;
    }
    return true;
  }
};
