/*
 * Seed-replayable differential fuzzing of all FIPS 205 parameter sets.
 * From the repo root, with F pointing to fastslhdsa/zig-out (Darwin archive):
 *
 *   O=/opt/homebrew/opt/openssl@4
 *   clang -O1 -g -mcpu=native -fsanitize=address,undefined \
 *     -fno-sanitize-recover=all -fno-omit-frame-pointer \
 *     -Iinclude -I"$F/include" -I"$O/include" \
 *     tests/c/fuzz_slhdsa.c out/dist/clever_pq.c "$F/lib/libfastslhdsa.a" \
 *     -L"$O/lib" -Wl,-rpath,"$O/lib" -lcrypto -o out/slh_bench/fuzz_slhdsa
 *   out/slh_bench/fuzz_slhdsa [seed [rounds [SLH-DSA-parameter-set]]]
 *
 * A round covers the full boundary/selector corpus with fresh seed, message,
 * context, opt_rand and bit-flip choices. The seed is printed before testing.
 */
#include <dlfcn.h>
#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <openssl/core_names.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/params.h>

#include "fastslhdsa.h"
#ifndef CLEVER_PQ_HEADER
#define CLEVER_PQ_HEADER "clever_pq.h"
#endif
#include CLEVER_PQ_HEADER

#if !defined(__APPLE__)
#error This harness shares hedged opt_rand via the Darwin fastslhdsa archive's getentropy call.
#endif
#if !OPENSSL_VERSION_PREREQ(4, 1)
#error OpenSSL 4.1 or newer is required.
#endif

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

typedef void (*Keygen)(uint8_t *, uint8_t *, const uint8_t *, const uint8_t *, const uint8_t *);
typedef bool (*Sign)(uint8_t *, const uint8_t *, const uint8_t *, uint64_t, const uint8_t *,
                     uint64_t, const uint8_t *, bool);
typedef bool (*Verify)(const uint8_t *, const uint8_t *, uint64_t, const uint8_t *,
                       uint64_t, const uint8_t *);
typedef bool (*SignPrehash)(uint8_t *, const uint8_t *, const uint8_t *, uint64_t, const uint8_t *,
                            uint64_t, uint8_t, const uint8_t *, bool);
typedef bool (*VerifyPrehash)(const uint8_t *, const uint8_t *, uint64_t, const uint8_t *,
                              uint64_t, uint8_t, const uint8_t *);

typedef struct {
    const char *name;
    int32_t id;
    size_t n, a, k, hp, layers, sig_len;
    bool shake;
    Keygen keygen;
    Sign sign;
    Verify verify;
    SignPrehash sign_ph;
    VerifyPrehash verify_ph;
} Set;

#define SET(tag, id, name, shake, n, a, k, hp, layers) \
    {"SLH-DSA-" name, FASTSLHDSA_##id, n, a, k, hp, layers, FASTSLHDSA_##id##_SIGNATURE_BYTES, \
     shake, pq_slhdsa_##tag##_keygen_internal, pq_slhdsa_##tag##_sign_hardened, \
     pq_slhdsa_##tag##_verify, pq_slhdsa_##tag##_sign_prehash, pq_slhdsa_##tag##_verify_prehash}

static const Set sets[] = {
    SET(sha2_128s, SHA2_128S, "SHA2-128s", false, 16, 12, 14, 9, 7),
    SET(sha2_128f, SHA2_128F, "SHA2-128f", false, 16, 6, 33, 3, 22),
    SET(sha2_192s, SHA2_192S, "SHA2-192s", false, 24, 14, 17, 9, 7),
    SET(sha2_192f, SHA2_192F, "SHA2-192f", false, 24, 8, 33, 3, 22),
    SET(sha2_256s, SHA2_256S, "SHA2-256s", false, 32, 14, 22, 8, 8),
    SET(sha2_256f, SHA2_256F, "SHA2-256f", false, 32, 9, 35, 4, 17),
    SET(shake_128s, SHAKE_128S, "SHAKE-128s", true, 16, 12, 14, 9, 7),
    SET(shake_128f, SHAKE_128F, "SHAKE-128f", true, 16, 6, 33, 3, 22),
    SET(shake_192s, SHAKE_192S, "SHAKE-192s", true, 24, 14, 17, 9, 7),
    SET(shake_192f, SHAKE_192F, "SHAKE-192f", true, 24, 8, 33, 3, 22),
    SET(shake_256s, SHAKE_256S, "SHAKE-256s", true, 32, 14, 22, 8, 8),
    SET(shake_256f, SHAKE_256F, "SHAKE-256f", true, 32, 9, 35, 4, 17),
};
#undef SET

typedef struct {
    int32_t fast_id;
    const char *digest;
    uint8_t oid_arc;
    size_t digest_len, boundary;
    bool xof;
} Prehash;

/* Indexed by Clever's 1-based selector. fastslhdsa's numbering differs. */
static const Prehash prehashes[] = {
    {FASTSLHDSA_PREHASH_SHA2_256,     "SHA256",     1, 32,  56, false},
    {FASTSLHDSA_PREHASH_SHA2_512,     "SHA512",     3, 64, 112, false},
    {FASTSLHDSA_PREHASH_SHAKE_128,    "SHAKE128",  11, 32, 168, true},
    {FASTSLHDSA_PREHASH_SHAKE_256,    "SHAKE256",  12, 64, 136, true},
    {FASTSLHDSA_PREHASH_SHA2_224,     "SHA224",     4, 28,  56, false},
    {FASTSLHDSA_PREHASH_SHA2_384,     "SHA384",     2, 48, 112, false},
    {FASTSLHDSA_PREHASH_SHA2_512_224, "SHA512-224", 5, 28, 112, false},
    {FASTSLHDSA_PREHASH_SHA2_512_256, "SHA512-256", 6, 32, 112, false},
    {FASTSLHDSA_PREHASH_SHA3_224,     "SHA3-224",   7, 28, 144, false},
    {FASTSLHDSA_PREHASH_SHA3_256,     "SHA3-256",   8, 32, 136, false},
    {FASTSLHDSA_PREHASH_SHA3_384,     "SHA3-384",   9, 48, 104, false},
    {FASTSLHDSA_PREHASH_SHA3_512,     "SHA3-512",  10, 64,  72, false},
};

typedef struct {
    const Set *set;
    uint64_t rng;
    uint8_t *pk, *sk, *sig, *ref;
    void *fast_signer;
    EVP_PKEY *openssl_pk, *openssl_sk;
    EVP_SIGNATURE *openssl_alg;
    size_t pure_cases, prehash_cases, flips, openssl_signatures;
    size_t rejected_contexts, rejected_ph_ids;
} Run;

static struct {
    const char *set, *phase;
    size_t round, msg_len, ctx_len;
    unsigned ph;
    bool hedged;
} where = {"setup", "setup", 0, 0, 0, 0, false};

static void fail(const char *check, int line)
{
    fprintf(stderr, "%s round=%zu %s msg=%zu ctx=%zu ph=%u hedged=%d: line %d: %s\n",
            where.set, where.round, where.phase, where.msg_len, where.ctx_len, where.ph,
            where.hedged, line, check);
    ERR_print_errors_fp(stderr);
    exit(EXIT_FAILURE);
}

#define CHECK(expr) do { if (!(expr)) fail(#expr, __LINE__); } while (0)

static void expect_fast(int32_t actual, int32_t expected, const char *call, int line)
{
    if (actual != expected) {
        fprintf(stderr, "fastslhdsa returned %s (%" PRId32 "), expected %s (%" PRId32 ")\n",
                fastslhdsa_status_string(actual), actual, fastslhdsa_status_string(expected), expected);
        fail(call, line);
    }
}
#define CHECK_FAST(call, expected) expect_fast((call), (expected), #call, __LINE__)

/*
 * The archive's unbound getentropy symbol resolves here. Keep the hook local
 * to this executable and arm it only during a single-threaded reference sign.
 * Every other call reaches libSystem. A missing draw or a size change fails
 * the test, so hedged comparisons cannot silently become deterministic.
 */
static _Thread_local const uint8_t *expected_entropy;
static _Thread_local size_t expected_entropy_len;
static _Thread_local unsigned entropy_calls;

__attribute__((visibility("hidden")))
int getentropy(void *buffer, size_t length)
{
    if (expected_entropy != NULL) {
        CHECK(entropy_calls == 0 && length == expected_entropy_len);
        memcpy(buffer, expected_entropy, length);
        ++entropy_calls;
        return 0;
    }
    int (*system_getentropy)(void *, size_t) = (int (*)(void *, size_t))dlsym(RTLD_NEXT, "getentropy");
    CHECK(system_getentropy != NULL);
    return system_getentropy(buffer, length);
}

/* SplitMix64 generates reproducible test material from the printed seed. */
static uint64_t next_u64(Run *run)
{
    uint64_t x = (run->rng += UINT64_C(0x9e3779b97f4a7c15));
    x = (x ^ (x >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    x = (x ^ (x >> 27)) * UINT64_C(0x94d049bb133111eb);
    return x ^ (x >> 31);
}

static void random_bytes(Run *run, uint8_t *out, size_t len)
{
    for (size_t i = 0; i < len;) {
        uint64_t word = next_u64(run);
        for (size_t byte = 0; byte < 8 && i < len; ++byte)
            out[i++] = (uint8_t)(word >> (8 * byte));
    }
}

static uint8_t *buffer(size_t len)
{
    uint8_t *p = malloc(len ? len : 1);
    CHECK(p != NULL);
    return p;
}

static bool all_zero(const uint8_t *p, size_t len)
{
    uint8_t bits = 0;
    for (size_t i = 0; i < len; ++i)
        bits |= p[i];
    return bits == 0;
}

static void generate_keys(Run *run)
{
    const Set *s = run->set;
    size_t n = s->n;
    uint8_t *seed = buffer(3 * n);
    uint8_t *pk = buffer(2 * n);
    uint8_t *sk = buffer(4 * n);
    where.phase = "key generation";
    random_bytes(run, seed, 3 * n);
    s->keygen(run->pk, run->sk, seed, seed + n, seed + 2 * n);
    CHECK_FAST(fastslhdsa_keygen_from_seed(s->id, seed, 3 * n, pk, 2 * n, sk, 4 * n),
               FASTSLHDSA_OK);
    CHECK(memcmp(run->pk, pk, 2 * n) == 0);
    CHECK(memcmp(run->sk, sk, 4 * n) == 0);
    CHECK_FAST(fastslhdsa_signer_init(run->fast_signer, fastslhdsa_signer_size(s->id, 0),
                                     s->id, sk, 4 * n, 1, 0), FASTSLHDSA_OK);
    run->openssl_pk = EVP_PKEY_new_raw_public_key_ex(NULL, s->name, NULL, pk, 2 * n);
    run->openssl_sk = EVP_PKEY_new_raw_private_key_ex(NULL, s->name, NULL, sk, 4 * n);
    CHECK(run->openssl_pk != NULL && run->openssl_sk != NULL);
    free(sk);
    free(pk);
    free(seed);
}

static void openssl_verify(const Run *run, const uint8_t *msg, size_t msg_len,
                           uint8_t *ctx, size_t ctx_len, bool encode)
{
    int encoding = encode;
    OSSL_PARAM params[] = {
        OSSL_PARAM_int(OSSL_SIGNATURE_PARAM_MESSAGE_ENCODING, &encoding),
        OSSL_PARAM_octet_string(OSSL_SIGNATURE_PARAM_CONTEXT_STRING, ctx, ctx_len),
        OSSL_PARAM_END,
    };
    EVP_PKEY_CTX *op = EVP_PKEY_CTX_new_from_pkey(NULL, run->openssl_pk, NULL);
    CHECK(op != NULL);
    CHECK(EVP_PKEY_verify_message_init(op, run->openssl_alg, params) == 1);
    CHECK(EVP_PKEY_verify(op, run->sig, run->set->sig_len, msg, msg_len) == 1);
    EVP_PKEY_CTX_free(op);
}

static void openssl_sign(Run *run, const uint8_t *msg, size_t msg_len, uint8_t *ctx,
                         size_t ctx_len, uint8_t *opt_rand, bool hedged)
{
    int deterministic = !hedged;
    OSSL_PARAM params[] = {
        OSSL_PARAM_octet_string(OSSL_SIGNATURE_PARAM_CONTEXT_STRING, ctx, ctx_len),
        OSSL_PARAM_int(OSSL_SIGNATURE_PARAM_DETERMINISTIC, &deterministic),
        OSSL_PARAM_END,
        OSSL_PARAM_END,
    };
    if (hedged)
        params[2] = OSSL_PARAM_construct_octet_string(OSSL_SIGNATURE_PARAM_TEST_ENTROPY,
                                                       opt_rand, run->set->n);

    EVP_PKEY_CTX *op = EVP_PKEY_CTX_new_from_pkey(NULL, run->openssl_sk, NULL);
    size_t sig_len = run->set->sig_len;
    CHECK(op != NULL);
    CHECK(EVP_PKEY_sign_message_init(op, run->openssl_alg, params) == 1);
    CHECK(EVP_PKEY_sign(op, run->ref, &sig_len, msg, msg_len) == 1);
    CHECK(sig_len == run->set->sig_len);
    CHECK(run->set->verify(run->pk, msg, msg_len, ctx, ctx_len, run->ref));
    CHECK(memcmp(run->sig, run->ref, sig_len) == 0);
    ++run->openssl_signatures;
    EVP_PKEY_CTX_free(op);
}

static void fast_sign(Run *run, const uint8_t *msg, size_t msg_len, const uint8_t *ctx,
                      size_t ctx_len, const uint8_t *opt_rand, bool hedged, unsigned ph)
{
    void *signer = run->fast_signer;
    size_t capacity = run->set->sig_len, len = 0;
    int32_t result;
    if (hedged) {
        expected_entropy = opt_rand;
        expected_entropy_len = run->set->n;
        entropy_calls = 0;
    }
    if (ph != 0) {
        int32_t id = prehashes[ph - 1].fast_id;
        result = hedged
            ? fastslhdsa_signer_sign_prehash(signer, id, msg, msg_len, ctx, ctx_len, run->ref, capacity, &len)
            : fastslhdsa_signer_sign_prehash_deterministic(signer, id, msg, msg_len, ctx, ctx_len,
                                                          run->ref, capacity, &len);
    } else {
        result = hedged
            ? fastslhdsa_signer_sign(signer, msg, msg_len, ctx, ctx_len, run->ref, capacity, &len)
            : fastslhdsa_signer_sign_deterministic(signer, msg, msg_len, ctx, ctx_len,
                                                   run->ref, capacity, &len);
    }
    expected_entropy = NULL;
    CHECK_FAST(result, FASTSLHDSA_OK);
    CHECK(!hedged || entropy_calls == 1);
    CHECK(len == capacity);
    CHECK(memcmp(run->sig, run->ref, len) == 0);
}

static void check_tampering(Run *run, const uint8_t *msg, size_t msg_len,
                            const uint8_t *ctx, size_t ctx_len)
{
    const Set *s = run->set;
    size_t fors = s->n, fors_stride = (s->a + 1) * s->n;
    size_t xmss = fors + s->k * fors_stride;
    size_t wots_len = (2 * s->n + 3) * s->n;
    size_t auth_len = s->hp * s->n;
    size_t tree = (size_t)(next_u64(run) % s->k);
    size_t layer = (size_t)(next_u64(run) % s->layers);
    size_t fors_row = fors + tree * fors_stride;
    size_t xmss_row = xmss + layer * (wots_len + auth_len);
    const struct { const char *name; size_t off, len; } regions[] = {
        {"tamper R", 0, s->n},
        {"tamper FORS sk", fors_row, s->n},
        {"tamper FORS auth", fors_row + s->n, s->a * s->n},
        {"tamper WOTS sig", xmss_row, wots_len},
        {"tamper XMSS auth", xmss_row + wots_len, auth_len},
    };
    CHECK(xmss + s->layers * (wots_len + auth_len) == s->sig_len);
    for (size_t i = 0; i < COUNT(regions); ++i) {
        where.phase = regions[i].name;
        size_t off = regions[i].off + (size_t)(next_u64(run) % regions[i].len);
        uint8_t bit = (uint8_t)(1u << (next_u64(run) & 7));
        run->sig[off] ^= bit;
        CHECK(!s->verify(run->pk, msg, msg_len, ctx, ctx_len, run->sig));
        CHECK_FAST(fastslhdsa_verify(s->id, run->pk, 2 * s->n, msg, msg_len,
                                     ctx, ctx_len, run->sig, s->sig_len), FASTSLHDSA_ERR_INVALID_SIGNATURE);
        run->sig[off] ^= bit;
        ++run->flips;
    }
}

static void pure_case(Run *run, size_t msg_len, size_t ctx_len, bool hedged, bool cross_sign)
{
    const Set *s = run->set;
    uint8_t *msg = buffer(msg_len), *ctx = buffer(ctx_len), *opt_rand = buffer(s->n);
    where.phase = "pure differential";
    where.msg_len = msg_len;
    where.ctx_len = ctx_len;
    where.ph = 0;
    where.hedged = hedged;
    random_bytes(run, msg, msg_len);
    random_bytes(run, ctx, ctx_len);
    random_bytes(run, opt_rand, s->n);
    CHECK(s->sign(run->sig, run->sk, msg, msg_len, ctx, ctx_len, opt_rand, hedged));
    fast_sign(run, msg, msg_len, ctx, ctx_len, opt_rand, hedged, 0);
    CHECK(s->verify(run->pk, msg, msg_len, ctx, ctx_len, run->sig));
    CHECK_FAST(fastslhdsa_verify(s->id, run->pk, 2 * s->n, msg, msg_len, ctx, ctx_len,
                                 run->sig, s->sig_len), FASTSLHDSA_OK);
    where.phase = "OpenSSL pure interoperability";
    openssl_verify(run, msg, msg_len, ctx, ctx_len, true);
    if (cross_sign)
        openssl_sign(run, msg, msg_len, ctx, ctx_len, opt_rand, hedged);
    check_tampering(run, msg, msg_len, ctx, ctx_len);
    ++run->pure_cases;
    free(opt_rand);
    free(ctx);
    free(msg);
}

/* Build FIPS 205 Algorithm 23's M' with OpenSSL's independent digest. */
static size_t encode_prehash(uint8_t *out, const Prehash *ph, const uint8_t *msg, size_t msg_len,
                             const uint8_t *ctx, size_t ctx_len)
{
    const uint8_t oid_prefix[] = {0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02};
    out[0] = 1;
    out[1] = (uint8_t)ctx_len;
    memcpy(out + 2, ctx, ctx_len);
    memcpy(out + 2 + ctx_len, oid_prefix, sizeof(oid_prefix));
    out[2 + ctx_len + sizeof(oid_prefix)] = ph->oid_arc;
    size_t prefix_len = 3 + ctx_len + sizeof(oid_prefix);
    EVP_MD *md = EVP_MD_fetch(NULL, ph->digest, NULL);
    EVP_MD_CTX *op = EVP_MD_CTX_new();
    CHECK(md != NULL && op != NULL);
    CHECK(EVP_DigestInit_ex2(op, md, NULL) == 1);
    CHECK(EVP_DigestUpdate(op, msg, msg_len) == 1);
    if (ph->xof) {
        CHECK(EVP_DigestFinalXOF(op, out + prefix_len, ph->digest_len) == 1);
    } else {
        unsigned len = 0;
        CHECK(EVP_DigestFinal_ex(op, out + prefix_len, &len) == 1);
        CHECK(len == ph->digest_len);
    }
    EVP_MD_CTX_free(op);
    EVP_MD_free(md);
    return prefix_len + ph->digest_len;
}

static void prehash_case(Run *run, unsigned ph, size_t ctx_len, bool hedged)
{
    const Set *s = run->set;
    const Prehash *info = &prehashes[ph - 1];
    size_t msg_len = info->boundary - (hedged ? 1u : 0u);
    uint8_t *msg = buffer(msg_len), *ctx = buffer(ctx_len), *opt_rand = buffer(s->n);
    uint8_t encoded[2 + 255 + 11 + 64];
    where.phase = "prehash differential";
    where.msg_len = msg_len;
    where.ctx_len = ctx_len;
    where.ph = ph;
    where.hedged = hedged;
    random_bytes(run, msg, msg_len);
    random_bytes(run, ctx, ctx_len);
    random_bytes(run, opt_rand, s->n);
    CHECK(s->sign_ph(run->sig, run->sk, msg, msg_len, ctx, ctx_len, (uint8_t)ph, opt_rand, hedged));
    fast_sign(run, msg, msg_len, ctx, ctx_len, opt_rand, hedged, ph);
    CHECK(s->verify_ph(run->pk, msg, msg_len, ctx, ctx_len, (uint8_t)ph, run->sig));
    CHECK_FAST(fastslhdsa_verify_prehash(s->id, info->fast_id, run->pk, 2 * s->n, msg, msg_len,
                                        ctx, ctx_len, run->sig, s->sig_len), FASTSLHDSA_OK);
    where.phase = "OpenSSL prehash interoperability";
    size_t encoded_len = encode_prehash(encoded, info, msg, msg_len, ctx, ctx_len);
    openssl_verify(run, encoded, encoded_len, ctx, 0, false);
    ++run->prehash_cases;
    free(opt_rand);
    free(ctx);
    free(msg);
}

static void check_rejections(Run *run)
{
    const Set *s = run->set;
    uint8_t msg[32], ctx[300], opt_rand[32];
    const size_t too_long[] = {256, 300};
    random_bytes(run, msg, sizeof(msg));
    random_bytes(run, ctx, sizeof(ctx));
    random_bytes(run, opt_rand, s->n);
    where.msg_len = sizeof(msg);
    where.ph = 0;
    where.phase = "overlong context";
    for (size_t i = 0; i < COUNT(too_long); ++i) {
        size_t len = too_long[i], out_len = SIZE_MAX;
        where.ctx_len = len;
        for (unsigned mode = 0; mode < 2; ++mode) {
            where.hedged = mode != 0;
            memset(run->ref, 0xa5, s->sig_len);
            CHECK(!s->sign(run->ref, run->sk, msg, sizeof(msg), ctx, len, opt_rand, where.hedged));
            CHECK(all_zero(run->ref, s->sig_len));
            CHECK(!s->sign_ph(run->ref, run->sk, msg, sizeof(msg), ctx, len, 1, opt_rand, where.hedged));
        }
        CHECK(!s->verify(run->pk, msg, sizeof(msg), ctx, len, run->sig));
        CHECK(!s->verify_ph(run->pk, msg, sizeof(msg), ctx, len, 1, run->sig));
        CHECK_FAST(fastslhdsa_signer_sign_deterministic(run->fast_signer, msg, sizeof(msg), ctx,
                                                        len, run->ref, s->sig_len, &out_len),
                   FASTSLHDSA_ERR_CONTEXT_TOO_LONG);
        CHECK_FAST(fastslhdsa_verify(s->id, run->pk, 2 * s->n, msg, sizeof(msg), ctx,
                                     len, run->sig, s->sig_len), FASTSLHDSA_ERR_CONTEXT_TOO_LONG);
        ++run->rejected_contexts;
    }
    where.phase = "invalid prehash selector";
    where.ctx_len = 1;
    where.hedged = false;
    for (unsigned ph = 0; ph <= UINT8_MAX; ++ph) {
        if (ph >= 1 && ph <= COUNT(prehashes))
            continue;
        where.ph = ph;
        size_t out_len = SIZE_MAX;
        CHECK(!s->sign_ph(run->ref, run->sk, msg, sizeof(msg), ctx, 1, (uint8_t)ph, opt_rand, false));
        CHECK(!s->verify_ph(run->pk, msg, sizeof(msg), ctx, 1, (uint8_t)ph, run->sig));
        CHECK_FAST(fastslhdsa_signer_sign_prehash_deterministic(run->fast_signer, (int32_t)ph, msg,
                              sizeof(msg), ctx, 1, run->ref, s->sig_len, &out_len), FASTSLHDSA_ERR_BAD_PARAM);
        CHECK_FAST(fastslhdsa_verify_prehash(s->id, (int32_t)ph, run->pk, 2 * s->n, msg,
                                            sizeof(msg), ctx, 1, run->sig, s->sig_len),
                   FASTSLHDSA_ERR_BAD_PARAM);
        ++run->rejected_ph_ids;
    }
}

static void cover_message_hash_padding(Run *run)
{
    const Set *s = run->set;
    size_t block = s->shake ? 136 : s->n == 16 ? 64 : 128;
    size_t preamble[] = {(s->shake ? 2 : 1) * s->n + 2, 3 * s->n + 2};
    size_t targets[] = {block - 1, block, block + 1};
    for (size_t i = 0; i < COUNT(preamble); ++i) {
        /* PRF_msg and H_msg both absorb the two-byte pure prefix at ctx_len=0. */
        for (size_t j = 0; j < COUNT(targets); ++j)
            pure_case(run, targets[j] - preamble[i], 0, (j & 1) != 0, false);
        if (!s->shake) {
            size_t length_field = s->n == 16 ? 8 : 16;
            size_t before = block - length_field - 1;
            pure_case(run, before - preamble[i], 0, false, false);
            pure_case(run, before + 1 - preamble[i], 0, true, false);
        }
    }
}

static void run_set(const Set *s, uint64_t rng, size_t rounds)
{
    const size_t messages[] = {0, 1, 15, 16, 32, 55, 56, 63, 64, 127, 128, 135, 136, 137, 272, 1000, 4096};
    const size_t contexts[] = {0, 1, 32, 255};
    where.set = s->name;
    where.phase = "setup";
    where.round = where.msg_len = where.ctx_len = where.ph = 0;
    where.hedged = false;
    size_t signer_len = fastslhdsa_signer_size(s->id, 0);
    CHECK(signer_len != 0);
    CHECK(fastslhdsa_public_key_bytes(s->id) == 2 * s->n);
    CHECK(fastslhdsa_secret_key_bytes(s->id) == 4 * s->n);
    CHECK(fastslhdsa_signature_bytes(s->id) == s->sig_len);
    Run run = {
        .set = s, .rng = rng,
        .pk = buffer(2 * s->n), .sk = buffer(4 * s->n),
        .sig = buffer(s->sig_len), .ref = buffer(s->sig_len),
        .fast_signer = buffer(signer_len),
        .openssl_alg = EVP_SIGNATURE_fetch(NULL, s->name, NULL),
    };
    CHECK(run.openssl_alg != NULL);
    for (size_t round = 0; round < rounds; ++round) {
        where.round = round + 1;
        where.msg_len = where.ctx_len = where.ph = 0;
        where.hedged = false;
        generate_keys(&run);
        for (size_t i = 0; i < COUNT(messages); ++i) {
            size_t ctx_len = contexts[(i + round) % COUNT(contexts)];
            pure_case(&run, messages[i], ctx_len, false, i == 0);
            pure_case(&run, messages[i], ctx_len, true, i == COUNT(messages) - 2);
        }
        cover_message_hash_padding(&run);
        for (unsigned ph = 1; ph <= COUNT(prehashes); ++ph) {
            size_t ctx_len = contexts[(ph - 1 + round) % COUNT(contexts)];
            prehash_case(&run, ph, ctx_len, false);
            prehash_case(&run, ph, ctx_len, true);
        }
        check_rejections(&run);
        CHECK_FAST(fastslhdsa_signer_destroy(run.fast_signer), FASTSLHDSA_OK);
        EVP_PKEY_free(run.openssl_sk);
        EVP_PKEY_free(run.openssl_pk);
    }
    printf("PASS %s keypairs=%zu pure=%zu prehash=%zu OpenSSL sign-back=%zu "
           "tamper=%zu rejected ctx=%zu rejected ph_id=%zu\n",
           s->name, rounds, run.pure_cases, run.prehash_cases, run.openssl_signatures,
           run.flips, run.rejected_contexts, run.rejected_ph_ids);
    fflush(stdout);
    EVP_SIGNATURE_free(run.openssl_alg);
    free(run.fast_signer);
    free(run.ref);
    free(run.sig);
    free(run.sk);
    free(run.pk);
}

static uint64_t parse_u64(const char *arg)
{
    char *end;
    CHECK(arg[0] >= '0' && arg[0] <= '9');
    errno = 0;
    uintmax_t value = strtoumax(arg, &end, 0);
    CHECK(errno == 0 && *end == '\0' && value <= UINT64_MAX);
    return (uint64_t)value;
}

int main(int argc, char **argv)
{
    if (argc > 4) {
        fprintf(stderr, "usage: %s [seed [rounds [SLH-DSA-parameter-set]]]\n", argv[0]);
        return EXIT_FAILURE;
    }
    uint64_t seed;
    if (argc >= 2)
        seed = parse_u64(argv[1]);
    else
        CHECK(getentropy(&seed, sizeof(seed)) == 0);
    uint64_t rounds = argc >= 3 ? parse_u64(argv[2]) : 1;
    CHECK(rounds > 0 && rounds < SIZE_MAX);
    CHECK_FAST(fastslhdsa_check_abi(FASTSLHDSA_ABI_VERSION), FASTSLHDSA_OK);
    printf("SLH-DSA differential fuzz seed=0x%016" PRIx64 " rounds=%" PRIu64
           " fastslhdsa=%s %s\n", seed, rounds, fastslhdsa_version(), OpenSSL_version(OPENSSL_VERSION));
    fflush(stdout);
    size_t tested = 0;
    for (size_t i = 0; i < COUNT(sets); ++i) {
        if (argc == 4 && strcmp(sets[i].name, argv[3]) != 0)
            continue;
        run_set(&sets[i], seed ^ ((uint64_t)sets[i].id << 32), (size_t)rounds);
        ++tested;
    }
    CHECK(tested != 0);
    printf("PASS %zu/%zu SLH-DSA parameter sets\n", tested, COUNT(sets));
    return EXIT_SUCCESS;
}
