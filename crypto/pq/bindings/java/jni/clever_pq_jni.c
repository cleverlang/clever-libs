#include <jni.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "clever_pq.h"
#ifndef _WIN32
#include "clever_pq_signer.h"
#define CLEVER_PQ_HAS_SIGNER 1
#endif

static const uint8_t DUMMY_BYTE = 0;

static void throw_ex(JNIEnv *env, const char *cls_name, const char *msg) {
  jclass cls = (*env)->FindClass(env, cls_name);
  if (cls) (*env)->ThrowNew(env, cls, msg);
}

static jbyteArray to_jbytes(JNIEnv *env, const uint8_t *buf, size_t len) {
  jbyteArray out = (*env)->NewByteArray(env, (jsize)len);
  if (out && len > 0) {
    (*env)->SetByteArrayRegion(env, out, 0, (jsize)len, (const jbyte *)buf);
  }
  return out;
}

static uint8_t *copy_jbytes(JNIEnv *env, jbyteArray arr, size_t *len_out) {
  if (!arr) {
    *len_out = 0;
    return NULL;
  }
  jsize n = (*env)->GetArrayLength(env, arr);
  *len_out = (size_t)n;
  if (n == 0) return NULL;
  uint8_t *buf = (uint8_t *)malloc((size_t)n);
  if (!buf) {
    throw_ex(env, "java/lang/OutOfMemoryError", "native allocation failed");
    return NULL;
  }
  (*env)->GetByteArrayRegion(env, arr, 0, n, (jbyte *)buf);
  return buf;
}

/* ============================ ML-KEM ============================ */

JNIEXPORT jobjectArray JNICALL Java_dev_cleverlang_pq_CleverPq_nativeMlkemKeygen(
    JNIEnv *env, jclass cls, jint variant, jbyteArray d_arr, jbyteArray z_arr) {
  (void)cls;
  size_t dl = 0, zl = 0;
  uint8_t *d = copy_jbytes(env, d_arr, &dl);
  uint8_t *z = copy_jbytes(env, z_arr, &zl);
  if (dl != 32 || zl != 32) {
    free(d); free(z);
    throw_ex(env, "java/lang/IllegalArgumentException", "d and z must be 32 bytes");
    return NULL;
  }
  size_t ek_len = (variant == 768) ? 1184 : 1568;
  size_t dk_len = (variant == 768) ? 2400 : 3168;
  uint8_t ek[1568], dk[3168];
  if (variant == 768) {
    pq_mlkem768_keygen_internal(ek, dk, d, z);
  } else if (variant == 1024) {
    pq_mlkem1024_keygen_internal(ek, dk, d, z);
  } else {
    free(d); free(z);
    throw_ex(env, "java/lang/IllegalArgumentException", "unsupported ML-KEM variant");
    return NULL;
  }
  free(d); free(z);
  jclass ba_cls = (*env)->FindClass(env, "[B");
  jobjectArray res = (*env)->NewObjectArray(env, 2, ba_cls, NULL);
  (*env)->SetObjectArrayElement(env, res, 0, to_jbytes(env, ek, ek_len));
  (*env)->SetObjectArrayElement(env, res, 1, to_jbytes(env, dk, dk_len));
  return res;
}

JNIEXPORT jobjectArray JNICALL Java_dev_cleverlang_pq_CleverPq_nativeMlkemEncaps(
    JNIEnv *env, jclass cls, jint variant, jbyteArray ek_arr, jbyteArray m_arr) {
  (void)cls;
  size_t ekl = 0, ml = 0;
  uint8_t *ek = copy_jbytes(env, ek_arr, &ekl);
  uint8_t *m = copy_jbytes(env, m_arr, &ml);
  size_t want_ek = (variant == 768) ? 1184 : 1568;
  size_t ct_len = (variant == 768) ? 1088 : 1568;
  if (ekl != want_ek || ml != 32) {
    free(ek); free(m);
    throw_ex(env, "java/lang/IllegalArgumentException", "invalid ek or m length");
    return NULL;
  }
  uint8_t ct[1568], ss[32];
  if (variant == 768) pq_mlkem768_encaps_internal(ct, ss, ek, m);
  else pq_mlkem1024_encaps_internal(ct, ss, ek, m);
  free(ek); free(m);
  jclass ba_cls = (*env)->FindClass(env, "[B");
  jobjectArray res = (*env)->NewObjectArray(env, 2, ba_cls, NULL);
  (*env)->SetObjectArrayElement(env, res, 0, to_jbytes(env, ct, ct_len));
  (*env)->SetObjectArrayElement(env, res, 1, to_jbytes(env, ss, 32));
  return res;
}

JNIEXPORT jbyteArray JNICALL Java_dev_cleverlang_pq_CleverPq_nativeMlkemDecaps(
    JNIEnv *env, jclass cls, jint variant, jbyteArray dk_arr, jbyteArray ct_arr) {
  (void)cls;
  size_t dkl = 0, ctl = 0;
  uint8_t *dk = copy_jbytes(env, dk_arr, &dkl);
  uint8_t *ct = copy_jbytes(env, ct_arr, &ctl);
  size_t want_dk = (variant == 768) ? 2400 : 3168;
  size_t want_ct = (variant == 768) ? 1088 : 1568;
  if (dkl != want_dk || ctl != want_ct) {
    free(dk); free(ct);
    throw_ex(env, "java/lang/IllegalArgumentException", "invalid dk or ct length");
    return NULL;
  }
  uint8_t ss[32];
  if (variant == 768) pq_mlkem768_decaps(ss, dk, ct);
  else pq_mlkem1024_decaps(ss, dk, ct);
  free(dk); free(ct);
  return to_jbytes(env, ss, 32);
}

/* ============================ ML-DSA ============================ */

JNIEXPORT jobjectArray JNICALL Java_dev_cleverlang_pq_CleverPq_nativeMldsaKeygen(
    JNIEnv *env, jclass cls, jint variant, jbyteArray xi_arr) {
  (void)cls;
  size_t xil = 0;
  uint8_t *xi = copy_jbytes(env, xi_arr, &xil);
  if (xil != 32) {
    free(xi);
    throw_ex(env, "java/lang/IllegalArgumentException", "xi must be 32 bytes");
    return NULL;
  }
  size_t pk_len = (variant == 44) ? 1312 : (variant == 65 ? 1952 : 2592);
  size_t sk_len = (variant == 44) ? 2560 : (variant == 65 ? 4032 : 4896);
  uint8_t pk[2592], sk[4896];
  if (variant == 44) pq_mldsa44_keygen_internal(pk, sk, xi);
  else if (variant == 65) pq_mldsa65_keygen_internal(pk, sk, xi);
  else if (variant == 87) pq_mldsa87_keygen_internal(pk, sk, xi);
  else {
    free(xi);
    throw_ex(env, "java/lang/IllegalArgumentException", "unsupported ML-DSA variant");
    return NULL;
  }
  free(xi);
  jclass ba_cls = (*env)->FindClass(env, "[B");
  jobjectArray res = (*env)->NewObjectArray(env, 2, ba_cls, NULL);
  (*env)->SetObjectArrayElement(env, res, 0, to_jbytes(env, pk, pk_len));
  (*env)->SetObjectArrayElement(env, res, 1, to_jbytes(env, sk, sk_len));
  return res;
}

JNIEXPORT jbyteArray JNICALL Java_dev_cleverlang_pq_CleverPq_nativeMldsaSign(
    JNIEnv *env, jclass cls, jint variant, jbyteArray sk_arr, jbyteArray msg_arr,
    jbyteArray ctx_arr, jbyteArray rnd_arr) {
  (void)cls;
  size_t skl = 0, msgl = 0, ctxl = 0, rndl = 0;
  uint8_t *sk = copy_jbytes(env, sk_arr, &skl);
  uint8_t *msg = copy_jbytes(env, msg_arr, &msgl);
  uint8_t *ctx = copy_jbytes(env, ctx_arr, &ctxl);
  uint8_t *rnd = copy_jbytes(env, rnd_arr, &rndl);
  size_t want_sk = (variant == 44) ? 2560 : (variant == 65 ? 4032 : 4896);
  size_t sig_len = (variant == 44) ? 2420 : (variant == 65 ? 3309 : 4627);
  if (skl != want_sk || rndl != 32 || ctxl > 255) {
    free(sk); free(msg); free(ctx); free(rnd);
    throw_ex(env, "java/lang/IllegalArgumentException", "invalid ML-DSA sign input");
    return NULL;
  }
  uint8_t sig[4627];
  const uint8_t *mp = msgl ? msg : &DUMMY_BYTE;
  const uint8_t *cp = ctxl ? ctx : &DUMMY_BYTE;
  bool ok = false;
  if (variant == 44) ok = pq_mldsa44_sign(sig, sk, mp, (uint64_t)msgl, cp, (uint64_t)ctxl, rnd);
  else if (variant == 65) ok = pq_mldsa65_sign(sig, sk, mp, (uint64_t)msgl, cp, (uint64_t)ctxl, rnd);
  else if (variant == 87) ok = pq_mldsa87_sign(sig, sk, mp, (uint64_t)msgl, cp, (uint64_t)ctxl, rnd);
  free(sk); free(msg); free(ctx); free(rnd);
  if (!ok) {
    throw_ex(env, "java/lang/IllegalStateException", "ML-DSA signing failed");
    return NULL;
  }
  return to_jbytes(env, sig, sig_len);
}

JNIEXPORT jboolean JNICALL Java_dev_cleverlang_pq_CleverPq_nativeMldsaVerify(
    JNIEnv *env, jclass cls, jint variant, jbyteArray pk_arr, jbyteArray msg_arr,
    jbyteArray ctx_arr, jbyteArray sig_arr) {
  (void)cls;
  size_t pkl = 0, msgl = 0, ctxl = 0, sigl = 0;
  uint8_t *pk = copy_jbytes(env, pk_arr, &pkl);
  uint8_t *msg = copy_jbytes(env, msg_arr, &msgl);
  uint8_t *ctx = copy_jbytes(env, ctx_arr, &ctxl);
  uint8_t *sig = copy_jbytes(env, sig_arr, &sigl);
  size_t want_pk = (variant == 44) ? 1312 : (variant == 65 ? 1952 : 2592);
  size_t want_sig = (variant == 44) ? 2420 : (variant == 65 ? 3309 : 4627);
  bool ok = false;
  if (pkl == want_pk && sigl == want_sig && ctxl <= 255) {
    const uint8_t *mp = msgl ? msg : &DUMMY_BYTE;
    const uint8_t *cp = ctxl ? ctx : &DUMMY_BYTE;
    if (variant == 44) ok = pq_mldsa44_verify(pk, mp, (uint64_t)msgl, cp, (uint64_t)ctxl, sig);
    else if (variant == 65) ok = pq_mldsa65_verify(pk, mp, (uint64_t)msgl, cp, (uint64_t)ctxl, sig);
    else if (variant == 87) ok = pq_mldsa87_verify(pk, mp, (uint64_t)msgl, cp, (uint64_t)ctxl, sig);
  }
  free(pk); free(msg); free(ctx); free(sig);
  return ok ? JNI_TRUE : JNI_FALSE;
}

/* ============================ SLH-DSA (12 sets) ============================ */

typedef void (*slh_keygen_fn)(uint8_t *, uint8_t *, const uint8_t *, const uint8_t *, const uint8_t *);
typedef bool (*slh_sign_fn)(uint8_t *, const uint8_t *, const uint8_t *, uint64_t, const uint8_t *, uint64_t, const uint8_t *, bool);
typedef bool (*slh_verify_fn)(const uint8_t *, const uint8_t *, uint64_t, const uint8_t *, uint64_t, const uint8_t *);

typedef struct {
  size_t n;
  size_t sig_bytes;
  slh_keygen_fn keygen;
  slh_sign_fn sign_hardened;
  slh_verify_fn verify;
} SlhDesc;

#define SLH_ENTRY(FAM, N, SIG) \
  {N, SIG, pq_slhdsa_##FAM##_keygen_internal, pq_slhdsa_##FAM##_sign_hardened, pq_slhdsa_##FAM##_verify}

static const SlhDesc SLH_SETS[12] = {
    SLH_ENTRY(sha2_128s, 16, 7856),   SLH_ENTRY(sha2_128f, 16, 17088),
    SLH_ENTRY(sha2_192s, 24, 16224),  SLH_ENTRY(sha2_192f, 24, 35664),
    SLH_ENTRY(sha2_256s, 32, 29792),  SLH_ENTRY(sha2_256f, 32, 49856),
    SLH_ENTRY(shake_128s, 16, 7856),  SLH_ENTRY(shake_128f, 16, 17088),
    SLH_ENTRY(shake_192s, 24, 16224), SLH_ENTRY(shake_192f, 24, 35664),
    SLH_ENTRY(shake_256s, 32, 29792), SLH_ENTRY(shake_256f, 32, 49856),
};

JNIEXPORT jobjectArray JNICALL Java_dev_cleverlang_pq_CleverPq_nativeSlhKeygen(
    JNIEnv *env, jclass cls, jint set_id, jbyteArray s1, jbyteArray s2, jbyteArray s3) {
  (void)cls;
  if (set_id < 1 || set_id > 12) {
    throw_ex(env, "java/lang/IllegalArgumentException", "invalid SLH-DSA set id");
    return NULL;
  }
  const SlhDesc *d = &SLH_SETS[set_id - 1];
  size_t l1 = 0, l2 = 0, l3 = 0;
  uint8_t *sk_seed = copy_jbytes(env, s1, &l1);
  uint8_t *sk_prf = copy_jbytes(env, s2, &l2);
  uint8_t *pk_seed = copy_jbytes(env, s3, &l3);
  if (l1 != d->n || l2 != d->n || l3 != d->n) {
    free(sk_seed); free(sk_prf); free(pk_seed);
    throw_ex(env, "java/lang/IllegalArgumentException", "invalid SLH-DSA seed lengths");
    return NULL;
  }
  uint8_t pk[64], sk[128];
  d->keygen(pk, sk, sk_seed, sk_prf, pk_seed);
  free(sk_seed); free(sk_prf); free(pk_seed);
  jclass ba_cls = (*env)->FindClass(env, "[B");
  jobjectArray res = (*env)->NewObjectArray(env, 2, ba_cls, NULL);
  (*env)->SetObjectArrayElement(env, res, 0, to_jbytes(env, pk, 2 * d->n));
  (*env)->SetObjectArrayElement(env, res, 1, to_jbytes(env, sk, 4 * d->n));
  return res;
}

JNIEXPORT jbyteArray JNICALL Java_dev_cleverlang_pq_CleverPq_nativeSlhSign(
    JNIEnv *env, jclass cls, jint set_id, jbyteArray sk_arr, jbyteArray msg_arr,
    jbyteArray ctx_arr, jbyteArray rnd_arr) {
  (void)cls;
  if (set_id < 1 || set_id > 12) {
    throw_ex(env, "java/lang/IllegalArgumentException", "invalid SLH-DSA set id");
    return NULL;
  }
  const SlhDesc *d = &SLH_SETS[set_id - 1];
  size_t skl = 0, msgl = 0, ctxl = 0, rndl = 0;
  uint8_t *sk = copy_jbytes(env, sk_arr, &skl);
  uint8_t *msg = copy_jbytes(env, msg_arr, &msgl);
  uint8_t *ctx = copy_jbytes(env, ctx_arr, &ctxl);
  uint8_t *rnd = copy_jbytes(env, rnd_arr, &rndl);
  bool hedged = (rnd_arr != NULL);
  if (skl != 4 * d->n || ctxl > 255 || (hedged && rndl != d->n)) {
    free(sk); free(msg); free(ctx); free(rnd);
    throw_ex(env, "java/lang/IllegalArgumentException", "invalid SLH-DSA sign input");
    return NULL;
  }
  uint8_t zeros[32] = {0};
  uint8_t *sig = (uint8_t *)malloc(d->sig_bytes);
  if (!sig) {
    free(sk); free(msg); free(ctx); free(rnd);
    throw_ex(env, "java/lang/OutOfMemoryError", "sig allocation failed");
    return NULL;
  }
  bool ok = d->sign_hardened(sig, sk, msgl ? msg : &DUMMY_BYTE, (uint64_t)msgl,
                             ctxl ? ctx : &DUMMY_BYTE, (uint64_t)ctxl,
                             hedged ? rnd : zeros, hedged);
  free(sk); free(msg); free(ctx); free(rnd);
  if (!ok) {
    free(sig);
    throw_ex(env, "java/lang/IllegalStateException", "SLH-DSA fault check failed");
    return NULL;
  }
  jbyteArray out = to_jbytes(env, sig, d->sig_bytes);
  free(sig);
  return out;
}

JNIEXPORT jboolean JNICALL Java_dev_cleverlang_pq_CleverPq_nativeSlhVerify(
    JNIEnv *env, jclass cls, jint set_id, jbyteArray pk_arr, jbyteArray msg_arr,
    jbyteArray ctx_arr, jbyteArray sig_arr) {
  (void)cls;
  if (set_id < 1 || set_id > 12) return JNI_FALSE;
  const SlhDesc *d = &SLH_SETS[set_id - 1];
  size_t pkl = 0, msgl = 0, ctxl = 0, sigl = 0;
  uint8_t *pk = copy_jbytes(env, pk_arr, &pkl);
  uint8_t *msg = copy_jbytes(env, msg_arr, &msgl);
  uint8_t *ctx = copy_jbytes(env, ctx_arr, &ctxl);
  uint8_t *sig = copy_jbytes(env, sig_arr, &sigl);
  bool ok = false;
  if (pkl == 2 * d->n && sigl == d->sig_bytes && ctxl <= 255) {
    ok = d->verify(pk, msgl ? msg : &DUMMY_BYTE, (uint64_t)msgl,
                   ctxl ? ctx : &DUMMY_BYTE, (uint64_t)ctxl, sig);
  }
  free(pk); free(msg); free(ctx); free(sig);
  return ok ? JNI_TRUE : JNI_FALSE;
}

/* ============================ Multi-threaded Cached Signer ============================ */

JNIEXPORT jlong JNICALL Java_dev_cleverlang_pq_CleverPq_nativeSignerNew(
    JNIEnv *env, jclass cls, jint set_id, jbyteArray sk_arr, jint threads, jint layers) {
  (void)cls;
#ifdef CLEVER_PQ_HAS_SIGNER
  size_t skl = 0;
  uint8_t *sk = copy_jbytes(env, sk_arr, &skl);
  Signer *h = NULL;
  int rc = clever_slhdsa_signer_new(&h, (uint8_t)set_id, sk, skl, (unsigned)threads, (unsigned)layers);
  free(sk);
  if (rc != 0) {
    throw_ex(env, "java/lang/IllegalStateException", "clever_slhdsa_signer_new failed");
    return 0;
  }
  return (jlong)(uintptr_t)h;
#else
  (void)set_id; (void)sk_arr; (void)threads; (void)layers;
  throw_ex(env, "java/lang/UnsupportedOperationException", "Signer requires POSIX pthreads");
  return 0;
#endif
}

JNIEXPORT jbyteArray JNICALL Java_dev_cleverlang_pq_CleverPq_nativeSignerSign(
    JNIEnv *env, jclass cls, jlong handle, jint set_id, jbyteArray msg_arr,
    jbyteArray ctx_arr, jbyteArray rnd_arr) {
  (void)cls;
#ifdef CLEVER_PQ_HAS_SIGNER
  if (!handle || set_id < 1 || set_id > 12) {
    throw_ex(env, "java/lang/IllegalStateException", "invalid signer handle");
    return NULL;
  }
  const SlhDesc *d = &SLH_SETS[set_id - 1];
  size_t msgl = 0, ctxl = 0, rndl = 0;
  uint8_t *msg = copy_jbytes(env, msg_arr, &msgl);
  uint8_t *ctx = copy_jbytes(env, ctx_arr, &ctxl);
  uint8_t *rnd = copy_jbytes(env, rnd_arr, &rndl);
  uint8_t *sig = (uint8_t *)malloc(d->sig_bytes);
  size_t written = 0;
  int rc = clever_slhdsa_signer_sign((Signer *)(uintptr_t)handle, msg, msgl, ctx, ctxl,
                                     rnd, rndl, sig, d->sig_bytes, &written);
  free(msg); free(ctx); free(rnd);
  if (rc != 0) {
    free(sig);
    throw_ex(env, "java/lang/IllegalStateException", "clever_slhdsa_signer_sign failed");
    return NULL;
  }
  jbyteArray out = to_jbytes(env, sig, written);
  free(sig);
  return out;
#else
  (void)handle; (void)set_id; (void)msg_arr; (void)ctx_arr; (void)rnd_arr;
  throw_ex(env, "java/lang/UnsupportedOperationException", "Signer requires POSIX pthreads");
  return NULL;
#endif
}

JNIEXPORT void JNICALL Java_dev_cleverlang_pq_CleverPq_nativeSignerFree(
    JNIEnv *env, jclass cls, jlong handle) {
  (void)env; (void)cls;
#ifdef CLEVER_PQ_HAS_SIGNER
  if (handle) clever_slhdsa_signer_free((Signer *)(uintptr_t)handle);
#else
  (void)handle;
#endif
}
