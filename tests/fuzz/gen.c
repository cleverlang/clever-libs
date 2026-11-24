/* The differential fuzzer's case generator. Each case is a random but plausible chain
 * (root -> [intermediates] -> end entity, plus decoy intermediates), built and signed with
 * OpenSSL's X509 API from random choices of the parts path validation looks at, then,
 * often, one certificate's tbsCertificate is mutated as a DER tree and re-signed with its
 * issuer's key, so the mutation survives the signature check and reaches the semantic
 * checks behind it. Some cases get raw byte damage instead (not re-signed: the parsers).
 *
 * Writes cases in tests/limbo/convert.py's format (expected = 2: unknown) to stdout.
 *     gen -n N -s SEED > cases.bin
 * The expected answer is not known: the cases are for comparing implementations
 * (tests/c/diff.c, tests/diff/report.py) and for running clever-x509 under ASan/UBSan. */
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- randomness ------------------------------------------------------------------------ */
static uint64_t rs = 88172645463325252ull;
static uint64_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
static int coin(int pct) { return (int)(rnd() % 100) < pct; }
static int pick(int n) { return (int)(rnd() % (uint64_t)n); }
/* a "wild" case takes every odd choice with its probability; a clean one none of them, so
 * that most clean chains are valid and their mutations land behind a working path */
static int wild;
static int odd(int pct) { return wild && coin(pct); }
#define ANY(a) a[pick((int)(sizeof a / sizeof a[0]))]

static const uint64_t NOW = 1767225600; /* 2026-01-01T00:00:00Z */

/* ---- keys ------------------------------------------------------------------------------ */
enum { K_ED25519, K_P256, K_RSA, K_N };
static EVP_PKEY *keys[6][K_N];   /* 6 identities, each with a key of every kind */

static EVP_PKEY *keygen(int kind) {
    if (kind == K_ED25519) return EVP_PKEY_Q_keygen(NULL, NULL, "ED25519");
    if (kind == K_P256) return EVP_PKEY_Q_keygen(NULL, NULL, "EC", "P-256");
    return EVP_PKEY_Q_keygen(NULL, NULL, "RSA", (size_t)2048);
}

static const EVP_MD *md_for(EVP_PKEY *k) {
    if (EVP_PKEY_is_a(k, "ED25519")) return NULL;
    static const EVP_MD *mds[3];
    if (!mds[0]) { mds[0] = EVP_sha256(); mds[1] = EVP_sha384(); mds[2] = EVP_sha512(); }
    return coin(80) ? mds[0] : mds[pick(3)];
}

/* ---- certificates ---------------------------------------------------------------------- */
static const char *const DNS[] = {"example.com", "*.example.com", "a.example.com", "*.a.example.com", "example.org",
    "*.org", "*.com", ".example.com", "a*.example.com", "*", "EXAMPLE.COM", "a..example.com", "-a.example.com",
    "a.example.com.", "192.0.2.1", "xn--nxasmq6b.com", "foo_bar.example.com", "b.a.example.com", "*.*.example.com",
    "example.com.evil.org", "localhost", "*.co.uk", "a-.example.com", "1.2.3.4.example.com", "123"};
static const char *const CLEAN_DNS[] = {"example.com", "*.example.com", "a.example.com", "*.a.example.com",
    "example.org", "b.a.example.com", "localhost", "x.example.com"};
static const char *const IPS[] = {"192.0.2.1", "192.0.2.2", "10.1.2.3", "2001:db8::1", "::1", "2001:db8::2"};
static const char *const HOSTS[] = {"example.com", "a.example.com", "b.a.example.com", "example.org", "EXAMPLE.com",
    "a.example.com.", "foo_bar.example.com", "xn--nxasmq6b.com", "x.example.com", "localhost", "192.0.2.1",
    "192.0.2.2", "2001:db8::1", "10.1.2.3", "192.000.2.1", "2001:DB8::1", "", "example.com.evil.org", "a.b.example.com"};
static const char *const NC_DNS[] = {"example.com", ".example.com", "a.example.com", "example.org", "com", "evil.org",
    "b.a.example.com", "xample.com"};
static const char *const NC_IP[] = {"192.0.2.0/255.255.255.0", "192.0.2.1/255.255.255.255", "10.0.0.0/255.0.0.0",
    "2001:db8::/ffff:ffff::", "0.0.0.0/0.0.0.0", "192.0.2.0/255.255.0.255"};
static const char *const NAMES[] = {"Root A", "Intermediate B", "Intermediate C", "Leaf", "Root A", "Other CA"};

typedef struct { X509 *x; int id; int kind; } cert;

static void add_ext(X509 *x, X509V3_CTX *ctx, int nid, const char *val) {
    X509_EXTENSION *e = X509V3_EXT_conf_nid(NULL, ctx, nid, val);
    if (e) { X509_add_ext(x, e, -1); X509_EXTENSION_free(e); }
    ERR_clear_error();
}

static void set_time(ASN1_TIME *t, int64_t off) {
    int64_t when = (int64_t)NOW + off;
    ASN1_TIME_adj(t, (time_t)when, 0, 0);
}

/* role: 0 root, 1 intermediate, 2 leaf */
static X509 *make(int role, int id, int kind, int issuer_id, int issuer_kind, X509 *issuer_x, char *san_out) {
    X509 *x = X509_new();
    X509_set_version(x, !odd(3) ? 2 : (coin(50) ? 0 : 1));
    ASN1_INTEGER *sn = ASN1_INTEGER_new();
    uint64_t s = !odd(5) ? (rnd() >> 1) | 1 : (coin(50) ? 0 : rnd());
    ASN1_INTEGER_set_uint64(sn, s);
    if (odd(3)) ASN1_INTEGER_set_int64(sn, -(int64_t)(rnd() >> 40));
    X509_set_serialNumber(x, sn); ASN1_INTEGER_free(sn);
    X509_NAME *subj = X509_NAME_new();
    if (!(role == 2 && odd(4)))
        X509_NAME_add_entry_by_txt(subj, "CN", MBSTRING_ASC, (const unsigned char *)(role == 2 && odd(50) ? ANY(DNS) : NAMES[id]), -1, -1, 0);
    if (coin(30)) X509_NAME_add_entry_by_txt(subj, "O", MBSTRING_ASC, (const unsigned char *)"Clever Test", -1, -1, 0);
    X509_set_subject_name(x, subj);
    if (issuer_x) X509_set_issuer_name(x, X509_get_subject_name(issuer_x)); else X509_set_issuer_name(x, subj);
    X509_NAME_free(subj);
    int64_t nb = -86400 * (int64_t)(1 + pick(400)), na = 86400 * (int64_t)(1 + pick(400));
    if (odd(6)) na = -86400;               /* expired */
    if (odd(6)) nb = 86400;                /* not yet valid */
    if (odd(3)) { int64_t t = nb; nb = na; na = t; }
    if (coin(4)) na = (int64_t)(2524608000ll - (int64_t)NOW) + 86400 * pick(4000);   /* past 2050: GeneralizedTime */
    set_time(X509_getm_notBefore(x), nb);
    set_time(X509_getm_notAfter(x), na);
    X509_set_pubkey(x, keys[id][kind]);
    X509V3_CTX ctx;
    X509V3_set_ctx(&ctx, issuer_x ? issuer_x : x, x, NULL, NULL, 0);
    /* basicConstraints */
    if (role < 2 ? !odd(5) : coin(40)) {
        char v[64];
        int ca = role < 2 ? !odd(4) : odd(10);
        snprintf(v, sizeof v, "%s%s%s", !odd(10) ? "critical," : "", ca ? "CA:TRUE" : "CA:FALSE",
                 ca && coin(30) ? (coin(50) ? ",pathlen:0" : ",pathlen:1") : "");
        add_ext(x, &ctx, NID_basic_constraints, v);
    }
    /* keyUsage */
    if (coin(70)) {
        const char *ku = role < 2 ? (!odd(10) ? "keyCertSign,cRLSign" : "digitalSignature")
                                  : (!odd(15) ? "digitalSignature" : (coin(50) ? "keyCertSign" : "keyEncipherment"));
        char v[96]; snprintf(v, sizeof v, "%s%s", !odd(20) ? "critical," : "", ku);
        add_ext(x, &ctx, NID_key_usage, v);
    }
    /* extKeyUsage */
    if (role == 2 ? !odd(15) : odd(25)) {
        static const char *const ekus[] = {"serverAuth", "clientAuth", "serverAuth,clientAuth", "anyExtendedKeyUsage",
            "codeSigning", "serverAuth,anyExtendedKeyUsage"};
        char v[96]; snprintf(v, sizeof v, "%s%s", odd(5) ? "critical," : "", role == 2 && !odd(30) ? (coin(80) ? "serverAuth" : "serverAuth,clientAuth") : ANY(ekus));
        add_ext(x, &ctx, NID_ext_key_usage, v);
    }
    /* key identifiers */
    if (!odd(8)) add_ext(x, &ctx, NID_subject_key_identifier, "hash");
    if (issuer_x && !odd(8)) add_ext(x, &ctx, NID_authority_key_identifier, !odd(10) ? "keyid:always" : "keyid,issuer:always");
    /* subjectAltName */
    if (role == 2 ? !odd(8) : odd(5)) {
        char v[512] = "";
        int n = 1 + pick(3);
        for (int i = 0; i < n; i++) {
            char one[96];
            if (coin(75)) snprintf(one, sizeof one, "DNS:%s", wild ? ANY(DNS) : ANY(CLEAN_DNS)); else snprintf(one, sizeof one, "IP:%s", ANY(IPS));
            if (odd(3)) snprintf(one, sizeof one, "email:a@example.com");
            if (odd(3)) snprintf(one, sizeof one, "URI:https://example.com/");
            if (i) strncat(v, ",", sizeof v - strlen(v) - 1);
            strncat(v, one, sizeof v - strlen(v) - 1);
        }
        if (san_out) snprintf(san_out, 512, "%s", v);
        char w[600]; snprintf(w, sizeof w, "%s%s", odd(4) ? "critical," : "", v);
        add_ext(x, &ctx, NID_subject_alt_name, w);
    }
    /* nameConstraints */
    if (role < 2 && coin(25)) {
        char v[512] = "critical";
        if (odd(8)) v[0] = 0;
        int n = 1 + pick(3);
        for (int i = 0; i < n; i++) {
            char one[128];
            const char *which = coin(60) ? "permitted" : "excluded";
            if (coin(70)) snprintf(one, sizeof one, "%s%s;DNS:%s", v[0] ? "," : "", which, ANY(NC_DNS));
            else if (coin(85)) snprintf(one, sizeof one, "%s%s;IP:%s", v[0] ? "," : "", which, ANY(NC_IP));
            else snprintf(one, sizeof one, "%s%s;email:example.com", v[0] ? "," : "", which);
            strncat(v, one, sizeof v - strlen(v) - 1);
        }
        add_ext(x, &ctx, NID_name_constraints, v);
    }
    /* an extension nobody knows */
    if (odd(4)) {
        ASN1_OBJECT *o = OBJ_txt2obj("1.3.6.1.4.1.55738.666.1", 1);
        ASN1_OCTET_STRING *v = ASN1_OCTET_STRING_new();
        ASN1_OCTET_STRING_set(v, (const unsigned char *)"\x05\x00", 2);
        X509_EXTENSION *e = X509_EXTENSION_create_by_OBJ(NULL, o, coin(50), v);
        if (e) { X509_add_ext(x, e, -1); X509_EXTENSION_free(e); }
        ASN1_OBJECT_free(o); ASN1_OCTET_STRING_free(v);
    }
    if (odd(3)) add_ext(x, &ctx, NID_policy_constraints, "critical,requireExplicitPolicy:0");
    if (coin(5)) add_ext(x, &ctx, NID_certificate_policies, "2.23.140.1.2.1");
    EVP_PKEY *ik = keys[issuer_id][issuer_kind];
    X509_sign(x, ik, md_for(ik));
    ERR_clear_error();
    return x;
}

/* ---- DER trees ------------------------------------------------------------------------- */
#define MAXN 4096
typedef struct {
    uint8_t tag;
    int parent, first, next;      /* tree links (-1: none) */
    const uint8_t *content; size_t len;
    uint8_t *own;                 /* replaced content (primitive) */
    int nonmin, indef;            /* length encoding mutations */
    int dead;                     /* deleted: never picked again */
} node;
static node nd[MAXN];
static int nn;

static int parse(const uint8_t *b, size_t n, int parent) {
    int first = -1, last = -1;
    size_t at = 0;
    while (at < n) {
        if (nn >= MAXN || n - at < 2) return -2;
        uint8_t tag = b[at];
        size_t hl, cl, l0 = b[at + 1];
        if (l0 < 0x80) { hl = 2; cl = l0; }
        else if (l0 == 0x81 && n - at >= 3) { hl = 3; cl = b[at + 2]; }
        else if (l0 == 0x82 && n - at >= 4) { hl = 4; cl = (size_t)b[at + 2] << 8 | b[at + 3]; }
        else if (l0 == 0x83 && n - at >= 5) { hl = 5; cl = (size_t)b[at + 2] << 16 | (size_t)b[at + 3] << 8 | b[at + 4]; }
        else return -2;
        if (cl > n - at - hl) return -2;
        int i = nn++;
        nd[i] = (node){tag, parent, -1, -1, b + at + hl, cl, NULL, 0, 0, 0};
        if (last >= 0) nd[last].next = i; else first = i;
        last = i;
        if ((tag & 0x20) && cl > 0) {
            int c = parse(b + at + hl, cl, i);
            if (c == -2) return -2;
            nd[i].first = c;
        }
        at += hl + cl;
    }
    return first;
}

typedef struct { uint8_t *b; size_t n, cap; } buf;
static void emit(buf *o, const void *p, size_t n) {
    if (o->n + n > o->cap) { o->cap = (o->n + n) * 2 + 256; o->b = realloc(o->b, o->cap); }
    memcpy(o->b + o->n, p, n); o->n += n;
}
static void emit_len(buf *o, size_t n, int nonmin) {
    uint8_t h[5];
    if (n < 0x80 && !nonmin) { h[0] = (uint8_t)n; emit(o, h, 1); }
    else if (n < 0x100 && nonmin < 2) { h[0] = 0x81; h[1] = (uint8_t)n; emit(o, h, 2); }
    else if (n < 0x10000) { h[0] = 0x82; h[1] = (uint8_t)(n >> 8); h[2] = (uint8_t)n; emit(o, h, 3); }
    else { h[0] = 0x83; h[1] = (uint8_t)(n >> 16); h[2] = (uint8_t)(n >> 8); h[3] = (uint8_t)n; emit(o, h, 4); }
}
static void ser(buf *o, int i);
static void ser_list(buf *o, int i) { for (; i >= 0; i = nd[i].next) ser(o, i); }
static void ser(buf *o, int i) {
    emit(o, &nd[i].tag, 1);
    buf inner = {0};
    if ((nd[i].tag & 0x20) && !nd[i].own) ser_list(&inner, nd[i].first);
    else emit(&inner, nd[i].own ? nd[i].own : nd[i].content, nd[i].len);
    if (nd[i].indef && (nd[i].tag & 0x20)) {
        uint8_t z[2] = {0, 0};
        emit(o, "\x80", 1); emit(o, inner.b, inner.n); emit(o, z, 2);
    } else {
        emit_len(o, inner.n, nd[i].nonmin);
        emit(o, inner.b, inner.n);
    }
    free(inner.b);
}

static void set_content(int i, const uint8_t *p, size_t n) {
    nd[i].own = malloc(n + 1); memcpy(nd[i].own, p, n); nd[i].len = n;
}

/* one mutation of a random node */
static const char *mutate_tree(int root) {
    if (nn <= 1) return "none";
    int i = 1 + pick(nn - 1);
    if (nd[i].dead || (nd[i].parent < 0 && nd[i].first < 0)) return "none";
    switch (pick(14)) {
    case 0: {   /* flip a bit of a primitive's content */
        if ((nd[i].tag & 0x20) || nd[i].len == 0) return "none";
        set_content(i, nd[i].content, nd[i].len);
        nd[i].own[pick((int)nd[i].len)] ^= (uint8_t)(1 << pick(8));
        return "bitflip"; }
    case 1: nd[i].nonmin = 1 + pick(2); return "nonminimal-length";
    case 2: nd[i].tag ^= (uint8_t)(1 << pick(8)); return "tag";
    case 3: {   /* delete */
        int p = nd[i].parent;
        int *link = p >= 0 ? &nd[p].first : NULL;
        if (!link) return "none";
        while (*link >= 0 && *link != i) link = &nd[*link].next;
        if (*link != i) return "none";
        *link = nd[i].next; nd[i].dead = 1;
        return "delete"; }
    case 4: {   /* duplicate */
        if (nn >= MAXN) return "none";
        int j = nn++; nd[j] = nd[i]; nd[j].next = nd[i].next; nd[i].next = j;
        if (nd[i].own) { nd[j].own = malloc(nd[i].len + 1); memcpy(nd[j].own, nd[i].own, nd[i].len); }
        return "duplicate"; }
    case 5: {   /* INTEGER sign padding */
        if (nd[i].tag != 0x02) return "none";
        uint8_t t[600]; if (nd[i].len > 590) return "none";
        t[0] = coin(50) ? 0x00 : 0xFF; memcpy(t + 1, nd[i].content, nd[i].len);
        set_content(i, t, nd[i].len + 1);
        return "integer-padding"; }
    case 6: {   /* BOOLEAN values */
        if (nd[i].tag != 0x01) return "none";
        uint8_t v = (uint8_t)ANY(((int[]){0, 1, 0x7f, 0xff}));
        set_content(i, &v, 1);
        return "boolean"; }
    case 7: {   /* truncate */
        if (nd[i].tag & 0x20 || nd[i].len == 0) return "none";
        set_content(i, nd[i].content, nd[i].len - 1);
        return "truncate"; }
    case 8: {   /* trailing NULL inside a constructed element */
        if (!(nd[i].tag & 0x20) || nn >= MAXN) return "none";
        int j = nn++; nd[j] = (node){0x05, i, -1, -1, (const uint8_t *)"", 0, NULL, 0, 0, 0};
        int *link = &nd[i].first; int guard = 0;
        while (*link >= 0 && guard++ < MAXN) link = &nd[*link].next;
        if (*link >= 0) return "none";
        *link = j;
        return "trailing-element"; }
    case 9: {   /* swap with the next sibling */
        int j = nd[i].next, p = nd[i].parent;
        if (j < 0 || p < 0) return "none";
        int *link = &nd[p].first;
        while (*link >= 0 && *link != i) link = &nd[*link].next;
        if (*link != i) return "none";
        nd[i].next = nd[j].next; nd[j].next = i; *link = j;
        return "swap"; }
    case 10: nd[i].indef = 1; return "indefinite";
    case 11: {  /* time: one digit, or the other Time type */
        if (nd[i].tag != 0x17 && nd[i].tag != 0x18) return "none";
        if (coin(50)) { nd[i].tag = nd[i].tag == 0x17 ? 0x18 : 0x17; return "time-type"; }
        set_content(i, nd[i].content, nd[i].len);
        nd[i].own[pick((int)nd[i].len)] = (uint8_t)("0123456789Z+-."[pick(14)]);
        return "time-digit"; }
    case 12: {  /* OID: a non-minimal arc */
        if (nd[i].tag != 0x06 || nd[i].len > 60) return "none";
        uint8_t t[64]; int at = pick((int)nd[i].len);
        memcpy(t, nd[i].content, (size_t)at); t[at] = 0x80; memcpy(t + at + 1, nd[i].content + at, nd[i].len - (size_t)at);
        set_content(i, t, nd[i].len + 1);
        return "oid-padding"; }
    default: {  /* random content of the same length */
        if ((nd[i].tag & 0x20) || nd[i].len == 0) return "none";
        set_content(i, nd[i].content, nd[i].len);
        for (size_t k = 0; k < nd[i].len; k++) if (coin(30)) nd[i].own[k] = (uint8_t)rnd();
        return "random-content"; }
    }
}

/* re-sign: the certificate built from tbs, the original's algorithm identifier and a
 * signature over tbs by k */
static int resign(buf *out, const uint8_t *tbs, size_t tl, const uint8_t *alg, size_t al, EVP_PKEY *k, const EVP_MD *md) {
    EVP_MD_CTX *mc = EVP_MD_CTX_new();
    size_t sl = 0;
    uint8_t sig[1024];
    int ok = EVP_DigestSignInit(mc, NULL, md, NULL, k) == 1 && EVP_DigestSign(mc, NULL, &sl, tbs, tl) == 1 &&
             sl <= sizeof sig && EVP_DigestSign(mc, sig, &sl, tbs, tl) == 1;
    EVP_MD_CTX_free(mc);
    ERR_clear_error();
    if (!ok) return 0;
    buf body = {0};
    emit(&body, tbs, tl); emit(&body, alg, al);
    uint8_t t = 0x03; emit(&body, &t, 1); emit_len(&body, sl + 1, 0); t = 0; emit(&body, &t, 1); emit(&body, sig, sl);
    t = 0x30; emit(out, &t, 1); emit_len(out, body.n, 0); emit(out, body.b, body.n);
    free(body.b);
    return 1;
}

/* the algorithm identifier element after the tbsCertificate in der */
static int split_cert(const uint8_t *d, size_t n, size_t *tbs_at, size_t *tbs_len, size_t *alg_at, size_t *alg_len) {
    nn = 0;
    if (parse(d, n, -1) != 0 || nd[0].first < 0) return 0;
    int t = nd[0].first, a = nd[t].next;
    if (a < 0) return 0;
    *tbs_at = (size_t)(nd[t].content - d) - (nd[t].len < 0x80 ? 2 : nd[t].len < 0x100 ? 3 : 4);
    *tbs_len = (size_t)(nd[t].content - d) + nd[t].len - *tbs_at;
    *alg_at = *tbs_at + *tbs_len;
    *alg_len = (size_t)(nd[a].content - d) + nd[a].len - *alg_at;
    return 1;
}

static void blob(const void *p, uint32_t n) { fwrite(&n, 4, 1, stdout); fwrite(p, 1, n, stdout); }

int main(int argc, char **argv) {
    long n = 1000; uint64_t seed = 1;
    for (int i = 1; i + 1 < argc; i++) {
        if (!strcmp(argv[i], "-n")) n = atol(argv[++i]);
        else if (!strcmp(argv[i], "-s")) seed = strtoull(argv[++i], NULL, 10);
    }
    rs ^= seed * 0x9E3779B97F4A7C15ull; for (int i = 0; i < 8; i++) rnd();
    for (int id = 0; id < 6; id++) for (int k = 0; k < K_N; k++) keys[id][k] = keygen(k);
    long mutated = 0, raw = 0;
    for (long c = 0; c < n; c++) {
        /* identities: 0 root, 1 and 2 intermediates, 3 leaf, 4 a second root key for the same
         * name (a cross-sign / rollover), 5 an unrelated CA */
        wild = coin(50);
        int kind[6]; for (int i = 0; i < 6; i++) kind[i] = coin(60) ? pick(K_N) : (int)(c % K_N);
        int depth = pick(3);               /* intermediates on the true path */
        X509 *root = make(0, 0, kind[0], 0, kind[0], NULL, NULL);
        X509 *ints[3] = {0};
        int up_id = 0, up_kind = kind[0]; X509 *up = root;
        for (int d = 0; d < depth; d++) {
            ints[d] = make(1, 1 + d, kind[1 + d], up_id, up_kind, up, NULL);
            up = ints[d]; up_id = 1 + d; up_kind = kind[1 + d];
        }
        char san[512] = "";
        X509 *leaf = make(2, 3, kind[3], up_id, up_kind, up, san);
        X509 *decoy = coin(30) ? make(1, coin(50) ? 5 : 1, kind[5], coin(50) ? 4 : 5, kind[4], coin(50) ? root : NULL, NULL) : NULL;
        /* DER: chain (leaf, intermediates in random order, decoy), anchors (root, maybe more) */
        uint8_t *der[6]; int len[6]; int m = 0;
        X509 *order[6]; order[m++] = leaf;
        for (int d = depth - 1; d >= 0; d--) order[m++] = ints[d];
        if (m > 2 && coin(30)) { X509 *t = order[1]; order[1] = order[m - 1]; order[m - 1] = t; }
        if (decoy) order[m++] = decoy;
        if (odd(4) && m > 1) m--;         /* a missing intermediate */
        for (int i = 0; i < m; i++) { der[i] = NULL; len[i] = i2d_X509(order[i], &der[i]); }
        uint8_t *rootder = NULL; int rootlen = i2d_X509(root, &rootder);
        /* mutation: one certificate (a chain one, or the root) re-signed by its issuer */
        const char *what = "none";
        buf mutated_der = {0};
        int target = pick(m + 1);          /* m: the root */
        if (coin(55)) {
            uint8_t *d = target < m ? der[target] : rootder; size_t dl = (size_t)(target < m ? len[target] : rootlen);
            size_t ta, tl, aa, al;
            if (split_cert(d, dl, &ta, &tl, &aa, &al)) {
                nn = 0;
                if (parse(d + ta, tl, -1) == 0) {
                    int k = 1 + pick(3);
                    for (int r = 0; r < k; r++) { const char *w = mutate_tree(0); if (strcmp(w, "none")) what = w; }
                    buf tbs = {0}; ser_list(&tbs, 0);
                    /* the issuer's key: root signs itself and the first intermediate (or the leaf) */
                    X509 *x = target < m ? order[target] : root;
                    int iid = 0, ik = kind[0];
                    if (x == leaf) { iid = up_id; ik = up_kind; }
                    for (int dd = 0; dd < depth; dd++) if (x == ints[dd]) { iid = dd == 0 ? 0 : dd; ik = dd == 0 ? kind[0] : kind[dd]; }
                    if (x == decoy) { iid = 4; ik = kind[4]; }
                    EVP_PKEY *key = keys[iid][ik];
                    if (resign(&mutated_der, tbs.b, tbs.n, d + aa, al, key, md_for(key))) mutated++;
                    else what = "none";
                    free(tbs.b);
                    for (int q = 0; q < nn; q++) free(nd[q].own);
                }
            }
        } else if (coin(15)) {
            /* raw damage, not re-signed */
            uint8_t *d = target < m ? der[target] : rootder; int dl = target < m ? len[target] : rootlen;
            int k = 1 + pick(4);
            for (int r = 0; r < k; r++) d[pick(dl)] ^= (uint8_t)(1 + pick(255));
            if (coin(20)) { if (target < m) len[target] = pick(dl); else rootlen = pick(rootlen); }
            what = "raw"; raw++;
        }
        buf chain = {0}, anchors = {0};
        for (int i = 0; i < m; i++) {
            if (i == target && mutated_der.n) emit(&chain, mutated_der.b, mutated_der.n); else emit(&chain, der[i], (size_t)len[i]);
        }
        if (target == m && mutated_der.n) emit(&anchors, mutated_der.b, mutated_der.n); else emit(&anchors, rootder, (size_t)rootlen);
        if (coin(15)) { X509 *other = make(0, 4, kind[4], 4, kind[4], NULL, NULL); uint8_t *o = NULL; int ol = i2d_X509(other, &o);
            emit(&anchors, o, (size_t)ol); OPENSSL_free(o); X509_free(other); }
        /* the host: usually one the leaf names */
        char host[128] = "";
        snprintf(host, sizeof host, "%s", ANY(HOSTS));
        if ((wild ? coin(40) : coin(85)) && san[0]) {
            const char *p = strstr(san, coin(70) ? "DNS:" : "IP:");
            if (p) { p = strchr(p, ':') + 1; size_t k = strcspn(p, ","); if (k < sizeof host) { memcpy(host, p, k); host[k] = 0; } }
            if (host[0] == '*') host[0] = 'w';
        }
        char id[96]; snprintf(id, sizeof id, "fuzz::s%llu::%ld::%s", (unsigned long long)seed, c, what);
        uint64_t when = NOW + (odd(5) ? (uint64_t)(86400 * 500) : 0);
        uint8_t purpose = odd(5) ? 1 : 0, expected = 2, skip = 0;
        blob(id, (uint32_t)strlen(id)); blob(chain.b, (uint32_t)chain.n); blob(anchors.b, (uint32_t)anchors.n);
        blob(host, (uint32_t)strlen(host));
        fwrite(&when, 8, 1, stdout); fwrite(&purpose, 1, 1, stdout); fwrite(&expected, 1, 1, stdout); fwrite(&skip, 1, 1, stdout);
        free(chain.b); free(anchors.b); free(mutated_der.b);
        for (int i = 0; i < m; i++) OPENSSL_free(der[i]);
        OPENSSL_free(rootder);
        X509_free(root); X509_free(leaf); for (int d = 0; d < depth; d++) X509_free(ints[d]); if (decoy) X509_free(decoy);
    }
    fprintf(stderr, "gen: %ld cases, %ld mutated and re-signed, %ld raw\n", n, mutated, raw);
    return 0;
}
