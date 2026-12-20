/* CPython extension over the clever-pq C ABI.
 *
 * This is the thin, index-based layer under clever_pq/__init__.py. It still validates every
 * length itself (raising ValueError), because a violated ABI precondition in the generated C
 * would trap and kill the interpreter. The GIL is released around every cryptographic call.
 *
 * Which families exist depends on the C source the extension was built against; setup.py
 * detects them from the header and defines CPQ_HAVE_SLHDSA / CPQ_HAVE_MLKEM / CPQ_HAVE_MLDSA.
 */
#define PY_SSIZE_T_CLEAN
#include <Python.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

typedef const uint8_t *cu8;
static const uint8_t EMPTY[1] = {0};

/* A (ptr, len) byte string; never NULL, even when empty. */
#define BYTES(b) ((b).len ? (cu8)(b).buf : EMPTY), (uint64_t)(b).len

static int check_len(const char *what, const Py_buffer *b, Py_ssize_t expected) {
    if (b->len != expected) {
        PyErr_Format(PyExc_ValueError, "%s must be %zd bytes, got %zd", what, expected, b->len);
        return -1;
    }
    return 0;
}

static int check_ctx(const Py_buffer *ctx) {
    if (ctx->len > 255) {
        PyErr_Format(PyExc_ValueError, "context must be at most 255 bytes, got %zd", ctx->len);
        return -1;
    }
    return 0;
}

static void release(Py_buffer *bufs[], int n) {
    for (int i = 0; i < n; i++)
        if (bufs[i]->obj) PyBuffer_Release(bufs[i]);
}

/* Wipes and frees a bytes object holding a secret that is not returned (error paths). */
static void drop_secret(PyObject *b) {
    if (b) {
        memset(PyBytes_AS_STRING(b), 0, (size_t)PyBytes_GET_SIZE(b));
        Py_DECREF(b);
    }
}

/* =============================================================== SLH-DSA (FIPS 205) */
#ifdef CPQ_HAVE_SLHDSA

#define SLH_SETS(X)                                                                  \
    X(sha2_128s, 16, 7856) X(sha2_128f, 16, 17088) X(sha2_192s, 24, 16224)          \
    X(sha2_192f, 24, 35664) X(sha2_256s, 32, 29792) X(sha2_256f, 32, 49856)         \
    X(shake_128s, 16, 7856) X(shake_128f, 16, 17088) X(shake_192s, 24, 16224)       \
    X(shake_192f, 24, 35664) X(shake_256s, 32, 29792) X(shake_256f, 32, 49856)

#define SLH_DECL(t, n, s)                                                                          \
    void pq_slhdsa_##t##_keygen_internal(uint8_t *, uint8_t *, cu8, cu8, cu8);                     \
    void pq_slhdsa_##t##_sign_internal(uint8_t *, cu8, cu8, uint64_t, cu8, bool);                  \
    bool pq_slhdsa_##t##_sign(uint8_t *, cu8, cu8, uint64_t, cu8, uint64_t, cu8, bool);            \
    bool pq_slhdsa_##t##_sign_hardened(uint8_t *, cu8, cu8, uint64_t, cu8, uint64_t, cu8, bool);   \
    bool pq_slhdsa_##t##_sign_prehash(uint8_t *, cu8, cu8, uint64_t, cu8, uint64_t, uint8_t, cu8,  \
                                      bool);                                                       \
    bool pq_slhdsa_##t##_verify_internal(cu8, cu8, uint64_t, cu8);                                 \
    bool pq_slhdsa_##t##_verify(cu8, cu8, uint64_t, cu8, uint64_t, cu8);                           \
    bool pq_slhdsa_##t##_verify_prehash(cu8, cu8, uint64_t, cu8, uint64_t, uint8_t, cu8);
SLH_SETS(SLH_DECL)

typedef struct {
    const char *tag;
    Py_ssize_t n, sig;
    void (*keygen_internal)(uint8_t *, uint8_t *, cu8, cu8, cu8);
    void (*sign_internal)(uint8_t *, cu8, cu8, uint64_t, cu8, bool);
    bool (*sign)(uint8_t *, cu8, cu8, uint64_t, cu8, uint64_t, cu8, bool);
    bool (*sign_hardened)(uint8_t *, cu8, cu8, uint64_t, cu8, uint64_t, cu8, bool);
    bool (*sign_prehash)(uint8_t *, cu8, cu8, uint64_t, cu8, uint64_t, uint8_t, cu8, bool);
    bool (*verify_internal)(cu8, cu8, uint64_t, cu8);
    bool (*verify)(cu8, cu8, uint64_t, cu8, uint64_t, cu8);
    bool (*verify_prehash)(cu8, cu8, uint64_t, cu8, uint64_t, uint8_t, cu8);
} slh_set;

#define SLH_ENTRY(t, n, s)                                                                    \
    {#t, n, s, pq_slhdsa_##t##_keygen_internal, pq_slhdsa_##t##_sign_internal,                \
     pq_slhdsa_##t##_sign, pq_slhdsa_##t##_sign_hardened, pq_slhdsa_##t##_sign_prehash,       \
     pq_slhdsa_##t##_verify_internal, pq_slhdsa_##t##_verify, pq_slhdsa_##t##_verify_prehash},
static const slh_set SLH[] = {SLH_SETS(SLH_ENTRY)};
#define SLH_COUNT ((int)(sizeof SLH / sizeof SLH[0]))

enum { MODE_INTERNAL = 0, MODE_PURE = 1, MODE_HARDENED = 2, MODE_PREHASH = 3 };

static const slh_set *slh_get(int i) {
    if (i < 0 || i >= SLH_COUNT) {
        PyErr_Format(PyExc_ValueError, "invalid SLH-DSA parameter set index %d", i);
        return NULL;
    }
    return &SLH[i];
}

static PyObject *slh_params(PyObject *self, PyObject *noargs) {
    PyObject *out = PyTuple_New(SLH_COUNT);
    if (!out) return NULL;
    for (int i = 0; i < SLH_COUNT; i++) {
        PyObject *t = Py_BuildValue("(snnnn)", SLH[i].tag, SLH[i].n, 2 * SLH[i].n, 4 * SLH[i].n,
                                    SLH[i].sig);
        if (!t) {
            Py_DECREF(out);
            return NULL;
        }
        PyTuple_SET_ITEM(out, i, t);
    }
    return out;
}

/* slh_keygen_internal(i, sk_seed, sk_prf, pk_seed) -> (pk, sk) */
static PyObject *slh_keygen_internal(PyObject *self, PyObject *args) {
    int i;
    Py_buffer a = {0}, b = {0}, c = {0};
    Py_buffer *bufs[] = {&a, &b, &c};
    PyObject *pk = NULL, *sk = NULL, *res = NULL;
    if (!PyArg_ParseTuple(args, "iy*y*y*", &i, &a, &b, &c)) return NULL;
    const slh_set *p = slh_get(i);
    if (!p || check_len("SK.seed", &a, p->n) || check_len("SK.prf", &b, p->n) ||
        check_len("PK.seed", &c, p->n))
        goto done;
    pk = PyBytes_FromStringAndSize(NULL, 2 * p->n);
    sk = PyBytes_FromStringAndSize(NULL, 4 * p->n);
    if (!pk || !sk) goto done;
    Py_BEGIN_ALLOW_THREADS
    p->keygen_internal((uint8_t *)PyBytes_AS_STRING(pk), (uint8_t *)PyBytes_AS_STRING(sk), a.buf,
                       b.buf, c.buf);
    Py_END_ALLOW_THREADS
    res = PyTuple_Pack(2, pk, sk);
done:
    Py_XDECREF(pk);
    if (res) Py_XDECREF(sk); else drop_secret(sk);
    release(bufs, 3);
    return res;
}

/* slh_sign(i, mode, sk, msg, ctx, ph_id, addrnd, hedged) -> bytes, or None if the C call
 * reported failure (hardened fault detection). */
static PyObject *slh_sign(PyObject *self, PyObject *args) {
    int i, mode, ph, hedged;
    Py_buffer sk = {0}, msg = {0}, ctx = {0}, rnd = {0};
    Py_buffer *bufs[] = {&sk, &msg, &ctx, &rnd};
    PyObject *sig = NULL;
    bool ok = true;
    if (!PyArg_ParseTuple(args, "iiy*y*y*iy*p", &i, &mode, &sk, &msg, &ctx, &ph, &rnd, &hedged))
        return NULL;
    const slh_set *p = slh_get(i);
    if (!p || check_len("secret key", &sk, 4 * p->n) || check_len("addrnd", &rnd, p->n) ||
        check_ctx(&ctx))
        goto fail;
    if (mode == MODE_PREHASH && (ph < 1 || ph > 12)) {
        PyErr_Format(PyExc_ValueError, "pre-hash id must be in 1..12, got %d", ph);
        goto fail;
    }
    if (mode < MODE_INTERNAL || mode > MODE_PREHASH) {
        PyErr_Format(PyExc_ValueError, "invalid signing mode %d", mode);
        goto fail;
    }
    sig = PyBytes_FromStringAndSize(NULL, p->sig);
    if (!sig) goto fail;
    uint8_t *out = (uint8_t *)PyBytes_AS_STRING(sig);
    Py_BEGIN_ALLOW_THREADS
    switch (mode) {
    case MODE_INTERNAL: p->sign_internal(out, sk.buf, BYTES(msg), rnd.buf, hedged); break;
    case MODE_PURE: ok = p->sign(out, sk.buf, BYTES(msg), BYTES(ctx), rnd.buf, hedged); break;
    case MODE_HARDENED:
        ok = p->sign_hardened(out, sk.buf, BYTES(msg), BYTES(ctx), rnd.buf, hedged);
        break;
    default: ok = p->sign_prehash(out, sk.buf, BYTES(msg), BYTES(ctx), (uint8_t)ph, rnd.buf, hedged);
    }
    Py_END_ALLOW_THREADS
    release(bufs, 4);
    if (!ok) {
        Py_DECREF(sig);
        Py_RETURN_NONE;
    }
    return sig;
fail:
    release(bufs, 4);
    return NULL;
}

/* slh_verify(i, mode, pk, msg, ctx, ph_id, sig) -> bool. Wrong lengths are a ValueError here;
 * the Python layer maps them to False before calling. */
static PyObject *slh_verify(PyObject *self, PyObject *args) {
    int i, mode, ph;
    Py_buffer pk = {0}, msg = {0}, ctx = {0}, sig = {0};
    Py_buffer *bufs[] = {&pk, &msg, &ctx, &sig};
    bool ok = false;
    if (!PyArg_ParseTuple(args, "iiy*y*y*iy*", &i, &mode, &pk, &msg, &ctx, &ph, &sig)) return NULL;
    const slh_set *p = slh_get(i);
    if (!p || check_len("public key", &pk, 2 * p->n) || check_len("signature", &sig, p->sig) ||
        check_ctx(&ctx))
        goto fail;
    if (mode == MODE_PREHASH && (ph < 1 || ph > 12)) {
        PyErr_Format(PyExc_ValueError, "pre-hash id must be in 1..12, got %d", ph);
        goto fail;
    }
    if (mode != MODE_INTERNAL && mode != MODE_PURE && mode != MODE_PREHASH) {
        PyErr_Format(PyExc_ValueError, "invalid verification mode %d", mode);
        goto fail;
    }
    Py_BEGIN_ALLOW_THREADS
    switch (mode) {
    case MODE_INTERNAL: ok = p->verify_internal(pk.buf, BYTES(msg), sig.buf); break;
    case MODE_PURE: ok = p->verify(pk.buf, BYTES(msg), BYTES(ctx), sig.buf); break;
    default: ok = p->verify_prehash(pk.buf, BYTES(msg), BYTES(ctx), (uint8_t)ph, sig.buf);
    }
    Py_END_ALLOW_THREADS
    release(bufs, 4);
    return PyBool_FromLong(ok);
fail:
    release(bufs, 4);
    return NULL;
}
#endif /* CPQ_HAVE_SLHDSA */

/* =============================================================== ML-KEM (FIPS 203) */
#ifdef CPQ_HAVE_MLKEM
#define MLKEM_SETS(X) X(768, 1184, 2400, 1088) X(1024, 1568, 3168, 1568)
#define MLKEM_DECL(t, ek, dk, ct)                                              \
    void pq_mlkem##t##_keygen_internal(uint8_t *, uint8_t *, cu8, cu8);        \
    void pq_mlkem##t##_encaps_internal(uint8_t *, uint8_t *, cu8, cu8);        \
    void pq_mlkem##t##_decaps(uint8_t *, cu8, cu8);                            \
    bool pq_mlkem##t##_check_ek(cu8);                                          \
    bool pq_mlkem##t##_check_dk(cu8);
MLKEM_SETS(MLKEM_DECL)

typedef struct {
    Py_ssize_t ek, dk, ct;
    void (*keygen_internal)(uint8_t *, uint8_t *, cu8, cu8);
    void (*encaps_internal)(uint8_t *, uint8_t *, cu8, cu8);
    void (*decaps)(uint8_t *, cu8, cu8);
    bool (*check_ek)(cu8);
    bool (*check_dk)(cu8);
} mlkem_set;
#define MLKEM_ENTRY(t, ek, dk, ct)                                                           \
    {ek, dk, ct, pq_mlkem##t##_keygen_internal, pq_mlkem##t##_encaps_internal,               \
     pq_mlkem##t##_decaps, pq_mlkem##t##_check_ek, pq_mlkem##t##_check_dk},
static const mlkem_set MLKEM[] = {MLKEM_SETS(MLKEM_ENTRY)};

static const mlkem_set *mlkem_get(int i) {
    if (i < 0 || i >= (int)(sizeof MLKEM / sizeof MLKEM[0])) {
        PyErr_Format(PyExc_ValueError, "invalid ML-KEM parameter set index %d", i);
        return NULL;
    }
    return &MLKEM[i];
}

static PyObject *mlkem_keygen_internal(PyObject *self, PyObject *args) {
    int i;
    Py_buffer d = {0}, z = {0};
    Py_buffer *bufs[] = {&d, &z};
    PyObject *ek = NULL, *dk = NULL, *res = NULL;
    if (!PyArg_ParseTuple(args, "iy*y*", &i, &d, &z)) return NULL;
    const mlkem_set *p = mlkem_get(i);
    if (!p || check_len("d", &d, 32) || check_len("z", &z, 32)) goto done;
    ek = PyBytes_FromStringAndSize(NULL, p->ek);
    dk = PyBytes_FromStringAndSize(NULL, p->dk);
    if (!ek || !dk) goto done;
    Py_BEGIN_ALLOW_THREADS
    p->keygen_internal((uint8_t *)PyBytes_AS_STRING(ek), (uint8_t *)PyBytes_AS_STRING(dk), d.buf,
                       z.buf);
    Py_END_ALLOW_THREADS
    res = PyTuple_Pack(2, ek, dk);
done:
    Py_XDECREF(ek);
    if (res) Py_XDECREF(dk); else drop_secret(dk);
    release(bufs, 2);
    return res;
}

static PyObject *mlkem_check(PyObject *args, bool dk_check) {
    int i;
    Py_buffer k = {0};
    if (!PyArg_ParseTuple(args, "iy*", &i, &k)) return NULL;
    const mlkem_set *p = mlkem_get(i);
    bool ok = false;
    if (p && k.len == (dk_check ? p->dk : p->ek)) {
        Py_BEGIN_ALLOW_THREADS
        ok = dk_check ? p->check_dk(k.buf) : p->check_ek(k.buf);
        Py_END_ALLOW_THREADS
    }
    PyBuffer_Release(&k);
    if (!p) return NULL;
    return PyBool_FromLong(ok);
}
static PyObject *mlkem_check_ek(PyObject *self, PyObject *args) { return mlkem_check(args, false); }
static PyObject *mlkem_check_dk(PyObject *self, PyObject *args) { return mlkem_check(args, true); }

/* mlkem_encaps_internal(i, ek, m) -> (ct, ss). The caller runs check_ek first. */
static PyObject *mlkem_encaps_internal(PyObject *self, PyObject *args) {
    int i;
    Py_buffer ek = {0}, m = {0};
    Py_buffer *bufs[] = {&ek, &m};
    PyObject *ct = NULL, *ss = NULL, *res = NULL;
    if (!PyArg_ParseTuple(args, "iy*y*", &i, &ek, &m)) return NULL;
    const mlkem_set *p = mlkem_get(i);
    if (!p || check_len("encapsulation key", &ek, p->ek) || check_len("m", &m, 32)) goto done;
    ct = PyBytes_FromStringAndSize(NULL, p->ct);
    ss = PyBytes_FromStringAndSize(NULL, 32);
    if (!ct || !ss) goto done;
    Py_BEGIN_ALLOW_THREADS
    p->encaps_internal((uint8_t *)PyBytes_AS_STRING(ct), (uint8_t *)PyBytes_AS_STRING(ss), ek.buf,
                       m.buf);
    Py_END_ALLOW_THREADS
    res = PyTuple_Pack(2, ct, ss);
done:
    Py_XDECREF(ct);
    if (res) Py_XDECREF(ss); else drop_secret(ss);
    release(bufs, 2);
    return res;
}

static PyObject *mlkem_decaps(PyObject *self, PyObject *args) {
    int i;
    Py_buffer dk = {0}, ct = {0};
    Py_buffer *bufs[] = {&dk, &ct};
    PyObject *ss = NULL;
    if (!PyArg_ParseTuple(args, "iy*y*", &i, &dk, &ct)) return NULL;
    const mlkem_set *p = mlkem_get(i);
    if (!p || check_len("decapsulation key", &dk, p->dk) || check_len("ciphertext", &ct, p->ct))
        goto done;
    ss = PyBytes_FromStringAndSize(NULL, 32);
    if (!ss) goto done;
    Py_BEGIN_ALLOW_THREADS
    p->decaps((uint8_t *)PyBytes_AS_STRING(ss), dk.buf, ct.buf);
    Py_END_ALLOW_THREADS
done:
    release(bufs, 2);
    return ss;
}
#endif /* CPQ_HAVE_MLKEM */

/* =============================================================== ML-DSA (FIPS 204) */
#ifdef CPQ_HAVE_MLDSA
#define MLDSA_SETS(X) X(44, 1312, 2560, 2420) X(65, 1952, 4032, 3309) X(87, 2592, 4896, 4627)
#define MLDSA_DECL(t, pk, sk, sig)                                                         \
    void pq_mldsa##t##_keygen_internal(uint8_t *, uint8_t *, cu8);                         \
    bool pq_mldsa##t##_sign_internal(uint8_t *, cu8, cu8, uint64_t, cu8);                  \
    bool pq_mldsa##t##_sign(uint8_t *, cu8, cu8, uint64_t, cu8, uint64_t, cu8);            \
    bool pq_mldsa##t##_sign_mu(uint8_t *, cu8, cu8, cu8);                                  \
    bool pq_mldsa##t##_verify_internal(cu8, cu8, uint64_t, cu8);                           \
    bool pq_mldsa##t##_verify(cu8, cu8, uint64_t, cu8, uint64_t, cu8);                     \
    bool pq_mldsa##t##_verify_mu(cu8, cu8, cu8);
MLDSA_SETS(MLDSA_DECL)

typedef struct {
    Py_ssize_t pk, sk, sig;
    void (*keygen_internal)(uint8_t *, uint8_t *, cu8);
    bool (*sign_internal)(uint8_t *, cu8, cu8, uint64_t, cu8);
    bool (*sign)(uint8_t *, cu8, cu8, uint64_t, cu8, uint64_t, cu8);
    bool (*sign_mu)(uint8_t *, cu8, cu8, cu8);
    bool (*verify_internal)(cu8, cu8, uint64_t, cu8);
    bool (*verify)(cu8, cu8, uint64_t, cu8, uint64_t, cu8);
    bool (*verify_mu)(cu8, cu8, cu8);
} mldsa_set;
#define MLDSA_ENTRY(t, pk, sk, sig)                                                          \
    {pk, sk, sig, pq_mldsa##t##_keygen_internal, pq_mldsa##t##_sign_internal,               \
     pq_mldsa##t##_sign, pq_mldsa##t##_sign_mu, pq_mldsa##t##_verify_internal,              \
     pq_mldsa##t##_verify, pq_mldsa##t##_verify_mu},
static const mldsa_set MLDSA[] = {MLDSA_SETS(MLDSA_ENTRY)};

/* ML-DSA modes: 0 internal (raw message), 1 pure (message + context), 2 external mu. */
enum { DSA_INTERNAL = 0, DSA_PURE = 1, DSA_MU = 2 };

static const mldsa_set *mldsa_get(int i) {
    if (i < 0 || i >= (int)(sizeof MLDSA / sizeof MLDSA[0])) {
        PyErr_Format(PyExc_ValueError, "invalid ML-DSA parameter set index %d", i);
        return NULL;
    }
    return &MLDSA[i];
}

static PyObject *mldsa_keygen_internal(PyObject *self, PyObject *args) {
    int i;
    Py_buffer xi = {0};
    PyObject *pk = NULL, *sk = NULL, *res = NULL;
    if (!PyArg_ParseTuple(args, "iy*", &i, &xi)) return NULL;
    const mldsa_set *p = mldsa_get(i);
    if (!p || check_len("xi", &xi, 32)) goto done;
    pk = PyBytes_FromStringAndSize(NULL, p->pk);
    sk = PyBytes_FromStringAndSize(NULL, p->sk);
    if (!pk || !sk) goto done;
    Py_BEGIN_ALLOW_THREADS
    p->keygen_internal((uint8_t *)PyBytes_AS_STRING(pk), (uint8_t *)PyBytes_AS_STRING(sk), xi.buf);
    Py_END_ALLOW_THREADS
    res = PyTuple_Pack(2, pk, sk);
done:
    Py_XDECREF(pk);
    if (res) Py_XDECREF(sk); else drop_secret(sk);
    PyBuffer_Release(&xi);
    return res;
}

/* mldsa_sign(i, mode, sk, msg_or_mu, ctx, rnd) -> bytes or None */
static PyObject *mldsa_sign(PyObject *self, PyObject *args) {
    int i, mode;
    Py_buffer sk = {0}, msg = {0}, ctx = {0}, rnd = {0};
    Py_buffer *bufs[] = {&sk, &msg, &ctx, &rnd};
    PyObject *sig = NULL;
    bool ok = false;
    if (!PyArg_ParseTuple(args, "iiy*y*y*y*", &i, &mode, &sk, &msg, &ctx, &rnd)) return NULL;
    const mldsa_set *p = mldsa_get(i);
    if (!p || check_len("secret key", &sk, p->sk) || check_len("rnd", &rnd, 32) || check_ctx(&ctx))
        goto fail;
    if (mode == DSA_MU && check_len("mu", &msg, 64)) goto fail;
    if (mode < DSA_INTERNAL || mode > DSA_MU) {
        PyErr_Format(PyExc_ValueError, "invalid signing mode %d", mode);
        goto fail;
    }
    sig = PyBytes_FromStringAndSize(NULL, p->sig);
    if (!sig) goto fail;
    uint8_t *out = (uint8_t *)PyBytes_AS_STRING(sig);
    Py_BEGIN_ALLOW_THREADS
    switch (mode) {
    case DSA_INTERNAL: ok = p->sign_internal(out, sk.buf, BYTES(msg), rnd.buf); break;
    case DSA_PURE: ok = p->sign(out, sk.buf, BYTES(msg), BYTES(ctx), rnd.buf); break;
    default: ok = p->sign_mu(out, sk.buf, msg.buf, rnd.buf);
    }
    Py_END_ALLOW_THREADS
    release(bufs, 4);
    if (!ok) {
        Py_DECREF(sig);
        Py_RETURN_NONE;
    }
    return sig;
fail:
    release(bufs, 4);
    return NULL;
}

/* mldsa_verify(i, mode, pk, msg_or_mu, ctx, sig) -> bool */
static PyObject *mldsa_verify(PyObject *self, PyObject *args) {
    int i, mode;
    Py_buffer pk = {0}, msg = {0}, ctx = {0}, sig = {0};
    Py_buffer *bufs[] = {&pk, &msg, &ctx, &sig};
    bool ok = false;
    if (!PyArg_ParseTuple(args, "iiy*y*y*y*", &i, &mode, &pk, &msg, &ctx, &sig)) return NULL;
    const mldsa_set *p = mldsa_get(i);
    if (!p || check_len("public key", &pk, p->pk) || check_len("signature", &sig, p->sig) ||
        check_ctx(&ctx))
        goto fail;
    if (mode == DSA_MU && check_len("mu", &msg, 64)) goto fail;
    if (mode < DSA_INTERNAL || mode > DSA_MU) {
        PyErr_Format(PyExc_ValueError, "invalid verification mode %d", mode);
        goto fail;
    }
    Py_BEGIN_ALLOW_THREADS
    switch (mode) {
    case DSA_INTERNAL: ok = p->verify_internal(pk.buf, BYTES(msg), sig.buf); break;
    case DSA_PURE: ok = p->verify(pk.buf, BYTES(msg), BYTES(ctx), sig.buf); break;
    default: ok = p->verify_mu(pk.buf, msg.buf, sig.buf);
    }
    Py_END_ALLOW_THREADS
    release(bufs, 4);
    return PyBool_FromLong(ok);
fail:
    release(bufs, 4);
    return NULL;
}
#endif /* CPQ_HAVE_MLDSA */

/* =============================================================== module */
static PyMethodDef methods[] = {
#ifdef CPQ_HAVE_SLHDSA
    {"slh_params", slh_params, METH_NOARGS, "Per-set (tag, n, pk, sk, sig) sizes."},
    {"slh_keygen_internal", slh_keygen_internal, METH_VARARGS, NULL},
    {"slh_sign", slh_sign, METH_VARARGS, NULL},
    {"slh_verify", slh_verify, METH_VARARGS, NULL},
#endif
#ifdef CPQ_HAVE_MLKEM
    {"mlkem_keygen_internal", mlkem_keygen_internal, METH_VARARGS, NULL},
    {"mlkem_encaps_internal", mlkem_encaps_internal, METH_VARARGS, NULL},
    {"mlkem_decaps", mlkem_decaps, METH_VARARGS, NULL},
    {"mlkem_check_ek", mlkem_check_ek, METH_VARARGS, NULL},
    {"mlkem_check_dk", mlkem_check_dk, METH_VARARGS, NULL},
#endif
#ifdef CPQ_HAVE_MLDSA
    {"mldsa_keygen_internal", mldsa_keygen_internal, METH_VARARGS, NULL},
    {"mldsa_sign", mldsa_sign, METH_VARARGS, NULL},
    {"mldsa_verify", mldsa_verify, METH_VARARGS, NULL},
#endif
    {NULL, NULL, 0, NULL},
};

static int exec_module(PyObject *m) {
    PyObject *fam = PyFrozenSet_New(NULL);
    if (!fam) return -1;
    const char *names[3];
    int k = 0;
#ifdef CPQ_HAVE_SLHDSA
    names[k++] = "slh_dsa";
#endif
#ifdef CPQ_HAVE_MLKEM
    names[k++] = "ml_kem";
#endif
#ifdef CPQ_HAVE_MLDSA
    names[k++] = "ml_dsa";
#endif
    for (int j = 0; j < k; j++) {
        PyObject *s = PyUnicode_FromString(names[j]);
        if (!s || PySet_Add(fam, s) < 0) {
            Py_XDECREF(s);
            Py_DECREF(fam);
            return -1;
        }
        Py_DECREF(s);
    }
    int rc = PyModule_AddObjectRef(m, "FAMILIES", fam);
    Py_DECREF(fam);
    return rc;
}

static PyModuleDef_Slot slots[] = {
    {Py_mod_exec, exec_module},
#ifdef Py_mod_multiple_interpreters
    {Py_mod_multiple_interpreters, Py_MOD_PER_INTERPRETER_GIL_SUPPORTED},
#endif
#ifdef Py_mod_gil
    {Py_mod_gil, Py_MOD_GIL_NOT_USED},
#endif
    {0, NULL},
};

static struct PyModuleDef moduledef = {
    PyModuleDef_HEAD_INIT, "clever_pq._native", "clever-pq C ABI (internal; use clever_pq).", 0,
    methods, slots, NULL, NULL, NULL,
};

PyMODINIT_FUNC PyInit__native(void) { return PyModuleDef_Init(&moduledef); }
