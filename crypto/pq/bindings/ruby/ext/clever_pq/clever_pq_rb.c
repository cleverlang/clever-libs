#include <ruby.h>
#include <ruby/thread.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "clever_pq.h"
#ifdef CLEVER_PQ_HAS_SIGNER
#include "clever_pq_signer.h"
#endif

static VALUE mCleverPQ;
static VALUE eError;
static VALUE eFaultError;

static const uint8_t DUMMY_BYTE = 0;

static const uint8_t *str_ptr(VALUE s, size_t *len_out) {
  StringValue(s);
  long n = RSTRING_LEN(s);
  *len_out = (size_t)n;
  return n == 0 ? &DUMMY_BYTE : (const uint8_t *)RSTRING_PTR(s);
}

static void check_len(const char *name, size_t got, size_t want) {
  if (got != want) {
    rb_raise(rb_eArgError, "%s must be %zu bytes (got %zu)", name, want, got);
  }
}

/* ============================ ML-KEM ============================ */

#define DEFINE_MLKEM(SUFFIX, EK, DK, CT)                                                        \
  static VALUE rb_mlkem##SUFFIX##_keygen(VALUE self, VALUE d_v, VALUE z_v) {                    \
    (void)self;                                                                                 \
    size_t dl, zl;                                                                              \
    const uint8_t *d = str_ptr(d_v, &dl);                                                       \
    const uint8_t *z = str_ptr(z_v, &zl);                                                       \
    check_len("d", dl, 32);                                                                     \
    check_len("z", zl, 32);                                                                     \
    VALUE ek = rb_str_buf_new(EK);                                                              \
    VALUE dk = rb_str_buf_new(DK);                                                              \
    rb_str_set_len(ek, EK);                                                                     \
    rb_str_set_len(dk, DK);                                                                     \
    pq_mlkem##SUFFIX##_keygen_internal((uint8_t *)RSTRING_PTR(ek), (uint8_t *)RSTRING_PTR(dk),  \
                                       d, z);                                                   \
    return rb_ary_new_from_args(2, ek, dk);                                                     \
  }                                                                                             \
  static VALUE rb_mlkem##SUFFIX##_encaps(VALUE self, VALUE ek_v, VALUE m_v) {                   \
    (void)self;                                                                                 \
    size_t ekl, ml;                                                                             \
    const uint8_t *ek = str_ptr(ek_v, &ekl);                                                    \
    const uint8_t *m = str_ptr(m_v, &ml);                                                       \
    check_len("ek", ekl, EK);                                                                   \
    check_len("m", ml, 32);                                                                     \
    VALUE ct = rb_str_buf_new(CT);                                                              \
    VALUE ss = rb_str_buf_new(32);                                                              \
    rb_str_set_len(ct, CT);                                                                     \
    rb_str_set_len(ss, 32);                                                                     \
    pq_mlkem##SUFFIX##_encaps_internal((uint8_t *)RSTRING_PTR(ct), (uint8_t *)RSTRING_PTR(ss),  \
                                       ek, m);                                                  \
    return rb_ary_new_from_args(2, ct, ss);                                                     \
  }                                                                                             \
  static VALUE rb_mlkem##SUFFIX##_decaps(VALUE self, VALUE dk_v, VALUE ct_v) {                  \
    (void)self;                                                                                 \
    size_t dkl, ctl;                                                                            \
    const uint8_t *dk = str_ptr(dk_v, &dkl);                                                    \
    const uint8_t *ct = str_ptr(ct_v, &ctl);                                                    \
    check_len("dk", dkl, DK);                                                                   \
    check_len("ct", ctl, CT);                                                                   \
    VALUE ss = rb_str_buf_new(32);                                                              \
    rb_str_set_len(ss, 32);                                                                     \
    pq_mlkem##SUFFIX##_decaps((uint8_t *)RSTRING_PTR(ss), dk, ct);                              \
    return ss;                                                                                  \
  }

DEFINE_MLKEM(768, 1184, 2400, 1088)
DEFINE_MLKEM(1024, 1568, 3168, 1568)

/* ============================ ML-DSA ============================ */

#define DEFINE_MLDSA(SUFFIX, PK, SK, SIG)                                                        \
  static VALUE rb_mldsa##SUFFIX##_keygen(VALUE self, VALUE xi_v) {                               \
    (void)self;                                                                                  \
    size_t xil;                                                                                  \
    const uint8_t *xi = str_ptr(xi_v, &xil);                                                     \
    check_len("xi", xil, 32);                                                                    \
    VALUE pk = rb_str_buf_new(PK);                                                               \
    VALUE sk = rb_str_buf_new(SK);                                                               \
    rb_str_set_len(pk, PK);                                                                      \
    rb_str_set_len(sk, SK);                                                                      \
    pq_mldsa##SUFFIX##_keygen_internal((uint8_t *)RSTRING_PTR(pk), (uint8_t *)RSTRING_PTR(sk),   \
                                       xi);                                                      \
    return rb_ary_new_from_args(2, pk, sk);                                                      \
  }                                                                                              \
  static VALUE rb_mldsa##SUFFIX##_sign(VALUE self, VALUE sk_v, VALUE msg_v, VALUE ctx_v,         \
                                       VALUE rnd_v) {                                            \
    (void)self;                                                                                  \
    size_t skl, msgl, ctxl, rndl;                                                                \
    const uint8_t *sk = str_ptr(sk_v, &skl);                                                     \
    const uint8_t *msg = str_ptr(msg_v, &msgl);                                                  \
    const uint8_t *ctx = str_ptr(ctx_v, &ctxl);                                                  \
    const uint8_t *rnd = str_ptr(rnd_v, &rndl);                                                  \
    check_len("sk", skl, SK);                                                                    \
    check_len("rnd", rndl, 32);                                                                  \
    if (ctxl > 255) rb_raise(rb_eArgError, "ctx must be <= 255 bytes");                          \
    VALUE sig = rb_str_buf_new(SIG);                                                             \
    rb_str_set_len(sig, SIG);                                                                    \
    if (!pq_mldsa##SUFFIX##_sign((uint8_t *)RSTRING_PTR(sig), sk, msg, (uint64_t)msgl, ctx,      \
                                 (uint64_t)ctxl, rnd)) {                                         \
      rb_raise(eError, "ML-DSA signing failed");                                                 \
    }                                                                                            \
    return sig;                                                                                  \
  }                                                                                              \
  static VALUE rb_mldsa##SUFFIX##_verify(VALUE self, VALUE pk_v, VALUE msg_v, VALUE ctx_v,       \
                                         VALUE sig_v) {                                          \
    (void)self;                                                                                  \
    size_t pkl, msgl, ctxl, sigl;                                                                \
    const uint8_t *pk = str_ptr(pk_v, &pkl);                                                     \
    const uint8_t *msg = str_ptr(msg_v, &msgl);                                                  \
    const uint8_t *ctx = str_ptr(ctx_v, &ctxl);                                                  \
    const uint8_t *sig = str_ptr(sig_v, &sigl);                                                  \
    if (pkl != PK || sigl != SIG || ctxl > 255) return Qfalse;                                   \
    return pq_mldsa##SUFFIX##_verify(pk, msg, (uint64_t)msgl, ctx, (uint64_t)ctxl, sig) ? Qtrue  \
                                                                                         : Qfalse;\
  }

DEFINE_MLDSA(44, 1312, 2560, 2420)
DEFINE_MLDSA(65, 1952, 4032, 3309)
DEFINE_MLDSA(87, 2592, 4896, 4627)

/* ============================ SLH-DSA (12 sets, GVL-free) ============================ */

typedef void (*slh_keygen_fn)(uint8_t *, uint8_t *, const uint8_t *, const uint8_t *, const uint8_t *);
typedef bool (*slh_sign_fn)(uint8_t *, const uint8_t *, const uint8_t *, uint64_t, const uint8_t *, uint64_t, const uint8_t *, bool);
typedef bool (*slh_verify_fn)(const uint8_t *, const uint8_t *, uint64_t, const uint8_t *, uint64_t, const uint8_t *);

typedef struct {
  uint8_t id;
  size_t n;
  size_t sig_bytes;
  slh_keygen_fn keygen;
  slh_sign_fn sign_hardened;
  slh_verify_fn verify;
} SlhDesc;

#define SLH_ENTRY(ID, FAM, N, SIG)                                                               \
  {ID, N, SIG, pq_slhdsa_##FAM##_keygen_internal, pq_slhdsa_##FAM##_sign_hardened,               \
   pq_slhdsa_##FAM##_verify}

static const SlhDesc SLH_SETS[12] = {
    SLH_ENTRY(1, sha2_128s, 16, 7856),   SLH_ENTRY(2, sha2_128f, 16, 17088),
    SLH_ENTRY(3, sha2_192s, 24, 16224),  SLH_ENTRY(4, sha2_192f, 24, 35664),
    SLH_ENTRY(5, sha2_256s, 32, 29792),  SLH_ENTRY(6, sha2_256f, 32, 49856),
    SLH_ENTRY(7, shake_128s, 16, 7856),  SLH_ENTRY(8, shake_128f, 16, 17088),
    SLH_ENTRY(9, shake_192s, 24, 16224), SLH_ENTRY(10, shake_192f, 24, 35664),
    SLH_ENTRY(11, shake_256s, 32, 29792), SLH_ENTRY(12, shake_256f, 32, 49856),
};

static const SlhDesc *get_slh_desc(VALUE id_v) {
  int id = NUM2INT(id_v);
  if (id < 1 || id > 12) rb_raise(rb_eArgError, "invalid SLH-DSA set id %d (expected 1..12)", id);
  return &SLH_SETS[id - 1];
}

typedef struct {
  const SlhDesc *d;
  uint8_t *sig;
  const uint8_t *sk;
  const uint8_t *msg;
  uint64_t msg_len;
  const uint8_t *ctx;
  uint64_t ctx_len;
  const uint8_t *rnd;
  bool hedged;
  bool ok;
} SlhSignJob;

static void *slh_sign_nogvl(void *arg) {
  SlhSignJob *j = (SlhSignJob *)arg;
  j->ok = j->d->sign_hardened(j->sig, j->sk, j->msg, j->msg_len, j->ctx, j->ctx_len, j->rnd, j->hedged);
  return NULL;
}

typedef struct {
  const SlhDesc *d;
  const uint8_t *pk;
  const uint8_t *msg;
  uint64_t msg_len;
  const uint8_t *ctx;
  uint64_t ctx_len;
  const uint8_t *sig;
  bool ok;
} SlhVerifyJob;

static void *slh_verify_nogvl(void *arg) {
  SlhVerifyJob *j = (SlhVerifyJob *)arg;
  j->ok = j->d->verify(j->pk, j->msg, j->msg_len, j->ctx, j->ctx_len, j->sig);
  return NULL;
}

static VALUE rb_slh_keygen(VALUE self, VALUE id_v, VALUE s1_v, VALUE s2_v, VALUE s3_v) {
  (void)self;
  const SlhDesc *d = get_slh_desc(id_v);
  size_t l1, l2, l3;
  const uint8_t *sk_seed = str_ptr(s1_v, &l1);
  const uint8_t *sk_prf = str_ptr(s2_v, &l2);
  const uint8_t *pk_seed = str_ptr(s3_v, &l3);
  check_len("sk_seed", l1, d->n);
  check_len("sk_prf", l2, d->n);
  check_len("pk_seed", l3, d->n);
  VALUE pk = rb_str_buf_new((long)(2 * d->n));
  VALUE sk = rb_str_buf_new((long)(4 * d->n));
  rb_str_set_len(pk, (long)(2 * d->n));
  rb_str_set_len(sk, (long)(4 * d->n));
  d->keygen((uint8_t *)RSTRING_PTR(pk), (uint8_t *)RSTRING_PTR(sk), sk_seed, sk_prf, pk_seed);
  return rb_ary_new_from_args(2, pk, sk);
}

static VALUE rb_slh_sign(VALUE self, VALUE id_v, VALUE sk_v, VALUE msg_v, VALUE ctx_v, VALUE rnd_v) {
  (void)self;
  const SlhDesc *d = get_slh_desc(id_v);
  size_t skl, msgl, ctxl;
  const uint8_t *sk = str_ptr(sk_v, &skl);
  const uint8_t *msg = str_ptr(msg_v, &msgl);
  const uint8_t *ctx = str_ptr(ctx_v, &ctxl);
  check_len("sk", skl, 4 * d->n);
  if (ctxl > 255) rb_raise(rb_eArgError, "ctx must be <= 255 bytes");

  uint8_t zeros[32] = {0};
  const uint8_t *rnd = zeros;
  bool hedged = false;
  if (!NIL_P(rnd_v)) {
    size_t rndl;
    rnd = str_ptr(rnd_v, &rndl);
    check_len("addrnd", rndl, d->n);
    hedged = true;
  }

  VALUE sig = rb_str_buf_new((long)d->sig_bytes);
  rb_str_set_len(sig, (long)d->sig_bytes);

  SlhSignJob job = {d, (uint8_t *)RSTRING_PTR(sig), sk, msg, (uint64_t)msgl, ctx, (uint64_t)ctxl, rnd, hedged, false};
  rb_thread_call_without_gvl(slh_sign_nogvl, &job, RUBY_UBF_IO, NULL);
  RB_GC_GUARD(sk_v);
  RB_GC_GUARD(msg_v);
  RB_GC_GUARD(ctx_v);
  RB_GC_GUARD(rnd_v);
  RB_GC_GUARD(sig);
  if (!job.ok) rb_raise(eFaultError, "SLH-DSA fault check failed");
  return sig;
}

static VALUE rb_slh_verify(VALUE self, VALUE id_v, VALUE pk_v, VALUE msg_v, VALUE ctx_v, VALUE sig_v) {
  (void)self;
  const SlhDesc *d = get_slh_desc(id_v);
  size_t pkl, msgl, ctxl, sigl;
  const uint8_t *pk = str_ptr(pk_v, &pkl);
  const uint8_t *msg = str_ptr(msg_v, &msgl);
  const uint8_t *ctx = str_ptr(ctx_v, &ctxl);
  const uint8_t *sig = str_ptr(sig_v, &sigl);
  if (pkl != 2 * d->n || sigl != d->sig_bytes || ctxl > 255) return Qfalse;

  SlhVerifyJob job = {d, pk, msg, (uint64_t)msgl, ctx, (uint64_t)ctxl, sig, false};
  rb_thread_call_without_gvl(slh_verify_nogvl, &job, RUBY_UBF_IO, NULL);
  RB_GC_GUARD(pk_v);
  RB_GC_GUARD(msg_v);
  RB_GC_GUARD(ctx_v);
  RB_GC_GUARD(sig_v);
  return job.ok ? Qtrue : Qfalse;
}

/* ============================ Multi-threaded Cached Signer ============================ */

#ifdef CLEVER_PQ_HAS_SIGNER
typedef struct {
  Signer *handle;
  const SlhDesc *desc;
} RbSigner;

static void rb_signer_free(void *p) {
  RbSigner *rs = (RbSigner *)p;
  if (rs->handle) clever_slhdsa_signer_free(rs->handle);
  xfree(rs);
}

static size_t rb_signer_memsize(const void *p) {
  (void)p;
  return sizeof(RbSigner);
}

static const rb_data_type_t rb_signer_type = {
    "CleverPQ::SLHDSASigner",
    {NULL, rb_signer_free, rb_signer_memsize},
    0,
    0,
    RUBY_TYPED_FREE_IMMEDIATELY,
};

static VALUE rb_signer_alloc(VALUE klass) {
  RbSigner *rs = ALLOC(RbSigner);
  rs->handle = NULL;
  rs->desc = NULL;
  return TypedData_Wrap_Struct(klass, &rb_signer_type, rs);
}

static VALUE rb_signer_init(VALUE self, VALUE id_v, VALUE sk_v, VALUE threads_v, VALUE layers_v) {
  RbSigner *rs;
  TypedData_Get_Struct(self, RbSigner, &rb_signer_type, rs);
  const SlhDesc *d = get_slh_desc(id_v);
  size_t skl;
  const uint8_t *sk = str_ptr(sk_v, &skl);
  unsigned threads = NUM2UINT(threads_v);
  unsigned layers = NUM2UINT(layers_v);
  int rc = clever_slhdsa_signer_new(&rs->handle, d->id, sk, skl, threads, layers);
  if (rc != 0) rb_raise(eError, "clever_slhdsa_signer_new failed (rc=%d)", rc);
  rs->desc = d;
  return self;
}

typedef struct {
  Signer *handle;
  const uint8_t *msg;
  size_t msg_len;
  const uint8_t *ctx;
  size_t ctx_len;
  const uint8_t *rnd;
  size_t rnd_len;
  uint8_t *sig;
  size_t cap;
  size_t written;
  int rc;
} SignerSignJob;

static void *signer_sign_nogvl(void *arg) {
  SignerSignJob *j = (SignerSignJob *)arg;
  j->rc = clever_slhdsa_signer_sign(j->handle, j->msg, j->msg_len, j->ctx, j->ctx_len, j->rnd,
                                    j->rnd_len, j->sig, j->cap, &j->written);
  return NULL;
}

static VALUE rb_signer_sign_raw(VALUE self, VALUE msg_v, VALUE ctx_v, VALUE rnd_v) {
  RbSigner *rs;
  TypedData_Get_Struct(self, RbSigner, &rb_signer_type, rs);
  if (!rs->handle || !rs->desc) rb_raise(eError, "signer closed");

  size_t msgl, ctxl, rndl = 0;
  const uint8_t *msg = str_ptr(msg_v, &msgl);
  const uint8_t *ctx = str_ptr(ctx_v, &ctxl);
  const uint8_t *rnd = NULL;
  if (!NIL_P(rnd_v)) {
    rnd = str_ptr(rnd_v, &rndl);
  }
  VALUE sig = rb_str_buf_new((long)rs->desc->sig_bytes);
  rb_str_set_len(sig, (long)rs->desc->sig_bytes);

  SignerSignJob job = {rs->handle, msgl ? msg : NULL, msgl, ctxl ? ctx : NULL, ctxl,
                       rndl ? rnd : NULL, rndl, (uint8_t *)RSTRING_PTR(sig), rs->desc->sig_bytes,
                       0, 0};
  rb_thread_call_without_gvl(signer_sign_nogvl, &job, RUBY_UBF_IO, NULL);
  RB_GC_GUARD(msg_v);
  RB_GC_GUARD(ctx_v);
  RB_GC_GUARD(rnd_v);
  RB_GC_GUARD(sig);
  if (job.rc == CLEVER_SLHDSA_FAULT) rb_raise(eFaultError, "SLH-DSA fault check failed");
  if (job.rc != 0) rb_raise(eError, "clever_slhdsa_signer_sign failed (rc=%d)", job.rc);
  return sig;
}

static VALUE rb_signer_close(VALUE self) {
  RbSigner *rs;
  TypedData_Get_Struct(self, RbSigner, &rb_signer_type, rs);
  if (rs->handle) {
    clever_slhdsa_signer_free(rs->handle);
    rs->handle = NULL;
  }
  return Qnil;
}
#endif

void Init_clever_pq_ext(void) {
  mCleverPQ = rb_define_module("CleverPQ");
  eError = rb_define_class_under(mCleverPQ, "Error", rb_eStandardError);
  eFaultError = rb_define_class_under(mCleverPQ, "FaultError", eError);

  VALUE mNative = rb_define_module_under(mCleverPQ, "Native");
  rb_define_module_function(mNative, "mlkem768_keygen", rb_mlkem768_keygen, 2);
  rb_define_module_function(mNative, "mlkem768_encaps", rb_mlkem768_encaps, 2);
  rb_define_module_function(mNative, "mlkem768_decaps", rb_mlkem768_decaps, 2);
  rb_define_module_function(mNative, "mlkem1024_keygen", rb_mlkem1024_keygen, 2);
  rb_define_module_function(mNative, "mlkem1024_encaps", rb_mlkem1024_encaps, 2);
  rb_define_module_function(mNative, "mlkem1024_decaps", rb_mlkem1024_decaps, 2);

  rb_define_module_function(mNative, "mldsa44_keygen", rb_mldsa44_keygen, 1);
  rb_define_module_function(mNative, "mldsa44_sign", rb_mldsa44_sign, 4);
  rb_define_module_function(mNative, "mldsa44_verify", rb_mldsa44_verify, 4);
  rb_define_module_function(mNative, "mldsa65_keygen", rb_mldsa65_keygen, 1);
  rb_define_module_function(mNative, "mldsa65_sign", rb_mldsa65_sign, 4);
  rb_define_module_function(mNative, "mldsa65_verify", rb_mldsa65_verify, 4);
  rb_define_module_function(mNative, "mldsa87_keygen", rb_mldsa87_keygen, 1);
  rb_define_module_function(mNative, "mldsa87_sign", rb_mldsa87_sign, 4);
  rb_define_module_function(mNative, "mldsa87_verify", rb_mldsa87_verify, 4);

  rb_define_module_function(mNative, "slh_keygen", rb_slh_keygen, 4);
  rb_define_module_function(mNative, "slh_sign", rb_slh_sign, 5);
  rb_define_module_function(mNative, "slh_verify", rb_slh_verify, 5);

#ifdef CLEVER_PQ_HAS_SIGNER
  VALUE cSigner = rb_define_class_under(mCleverPQ, "SLHDSASignerHandle", rb_cObject);
  rb_define_alloc_func(cSigner, rb_signer_alloc);
  rb_define_method(cSigner, "initialize", rb_signer_init, 4);
  rb_define_method(cSigner, "sign_raw", rb_signer_sign_raw, 3);
  rb_define_method(cSigner, "close", rb_signer_close, 0);
#endif
}
