#include "refs.h"
#include <string.h>
#include "upb/mem/arena.h"
#include "upb/wire/decode.h"
#include "upb/wire/encode.h"
#include "addressbook.upb_minitable.h"
#include "conformance.upb_minitable.h"
#include "orderbook.upb_minitable.h"
#include "telemetry.upb_minitable.h"
#include "upb/message/message.h"

static const upb_MiniTable *table(int ty) {
  switch (ty) {
  case T_TESTALL: return &cp__conformance__TestAll_msg_init;
  case T_LOGBATCH: return &cp__telemetry__LogBatch_msg_init;
  case T_ENVELOPE: return &cp__orderbook__Envelope_msg_init;
  case T_ADDRESSBOOK: return &cp__addressbook__AddressBook_msg_init;
  case T_ADDRESSBOOKLITE: return &cp__addressbook__AddressBookLite_msg_init;
  default: return &cp__addressbook__Nothing_msg_init;
  }
}

ptrdiff_t ref_upb(int ty, const uint8_t *p, size_t n, uint8_t *out, size_t cap) {
  const upb_MiniTable *t = table(ty);
  upb_Arena *a = upb_Arena_New();
  upb_Message *m = upb_Message_New(t, a);
  ptrdiff_t r = -1;
  if (upb_Decode((const char *)p, n, m, t, NULL, 0, a) == kUpb_DecodeStatus_Ok) {
    char *buf; size_t sz;
    if (upb_Encode(m, t, kUpb_EncodeOption_SkipUnknown | kUpb_EncodeOption_Deterministic, a, &buf, &sz) != kUpb_EncodeStatus_Ok) r = -3;
    else if (sz > cap) r = -2;
    else { memcpy(out, buf, sz); r = (ptrdiff_t)sz; }
  }
  upb_Arena_Free(a);
  return r;
}
