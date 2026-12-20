//go:build !clever_pq_no_mldsa

package cleverpq

/*
#include <stdbool.h>
#include <stdint.h>
typedef const uint8_t *cu8;
#define MLDSA_SETS(X) X(44) X(65) X(87)
#define MLDSA_DECL(t) \
	void pq_mldsa##t##_keygen_internal(uint8_t *, uint8_t *, cu8); \
	bool pq_mldsa##t##_sign_internal(uint8_t *, cu8, cu8, uint64_t, cu8); \
	bool pq_mldsa##t##_sign(uint8_t *, cu8, cu8, uint64_t, cu8, uint64_t, cu8); \
	bool pq_mldsa##t##_sign_mu(uint8_t *, cu8, cu8, cu8); \
	bool pq_mldsa##t##_verify_internal(cu8, cu8, uint64_t, cu8); \
	bool pq_mldsa##t##_verify(cu8, cu8, uint64_t, cu8, uint64_t, cu8); \
	bool pq_mldsa##t##_verify_mu(cu8, cu8, cu8);
MLDSA_SETS(MLDSA_DECL)

typedef struct {
	void (*keygen_internal)(uint8_t *, uint8_t *, cu8);
	bool (*sign_internal)(uint8_t *, cu8, cu8, uint64_t, cu8);
	bool (*sign)(uint8_t *, cu8, cu8, uint64_t, cu8, uint64_t, cu8);
	bool (*sign_mu)(uint8_t *, cu8, cu8, cu8);
	bool (*verify_internal)(cu8, cu8, uint64_t, cu8);
	bool (*verify)(cu8, cu8, uint64_t, cu8, uint64_t, cu8);
	bool (*verify_mu)(cu8, cu8, cu8);
} cpq_mldsa_fns;
#define MLDSA_ENTRY(t) { pq_mldsa##t##_keygen_internal, pq_mldsa##t##_sign_internal, \
	pq_mldsa##t##_sign, pq_mldsa##t##_sign_mu, pq_mldsa##t##_verify_internal, \
	pq_mldsa##t##_verify, pq_mldsa##t##_verify_mu },
static const cpq_mldsa_fns CPQ_MLDSA[3] = { MLDSA_SETS(MLDSA_ENTRY) };

enum { CPQ_DSA_INTERNAL = 0, CPQ_DSA_PURE = 1, CPQ_DSA_MU = 2 };

static void cpq_mldsa_keygen(int i, uint8_t *pk, uint8_t *sk, cu8 xi) {
	CPQ_MLDSA[i].keygen_internal(pk, sk, xi);
}
static bool cpq_mldsa_sign(int i, int mode, uint8_t *sig, cu8 sk, cu8 msg, uint64_t msg_len,
                           cu8 ctx, uint64_t ctx_len, cu8 rnd) {
	const cpq_mldsa_fns *f = &CPQ_MLDSA[i];
	switch (mode) {
	case CPQ_DSA_INTERNAL: return f->sign_internal(sig, sk, msg, msg_len, rnd);
	case CPQ_DSA_PURE: return f->sign(sig, sk, msg, msg_len, ctx, ctx_len, rnd);
	default: return f->sign_mu(sig, sk, msg, rnd);
	}
}
static bool cpq_mldsa_verify(int i, int mode, cu8 pk, cu8 msg, uint64_t msg_len, cu8 ctx,
                             uint64_t ctx_len, cu8 sig) {
	const cpq_mldsa_fns *f = &CPQ_MLDSA[i];
	switch (mode) {
	case CPQ_DSA_INTERNAL: return f->verify_internal(pk, msg, msg_len, sig);
	case CPQ_DSA_PURE: return f->verify(pk, msg, msg_len, ctx, ctx_len, sig);
	default: return f->verify_mu(pk, msg, sig);
	}
}
*/
import "C"

import (
	"fmt"
	"io"
)

// MlDsaParam is a FIPS 204 ML-DSA parameter set.
type MlDsaParam int

// ML-DSA parameter sets.
const (
	MlDsa44 MlDsaParam = iota
	MlDsa65
	MlDsa87
)

// MlDsaMuSize is the length of the external message representative mu.
const MlDsaMuSize = 64

func (p MlDsaParam) valid() bool { return p >= MlDsa44 && p <= MlDsa87 }

func (p MlDsaParam) mustValid() {
	if !p.valid() {
		panic(fmt.Sprintf("cleverpq: invalid MlDsaParam %d", int(p)))
	}
}

// String returns "ML-DSA-44", "ML-DSA-65" or "ML-DSA-87".
func (p MlDsaParam) String() string {
	if !p.valid() {
		return fmt.Sprintf("MlDsaParam(%d)", int(p))
	}
	return [3]string{"ML-DSA-44", "ML-DSA-65", "ML-DSA-87"}[p]
}

// PublicKeySize is the public key length.
func (p MlDsaParam) PublicKeySize() int { p.mustValid(); return [3]int{1312, 1952, 2592}[p] }

// PrivateKeySize is the private key length.
func (p MlDsaParam) PrivateKeySize() int { p.mustValid(); return [3]int{2560, 4032, 4896}[p] }

// SignatureSize is the signature length.
func (p MlDsaParam) SignatureSize() int { p.mustValid(); return [3]int{2420, 3309, 4627}[p] }

// KeygenInternal is FIPS 204 Algorithm 6: (pk, sk) from the 32-byte seed xi.
func (p MlDsaParam) KeygenInternal(xi []byte) (pk, sk []byte, err error) {
	if err = checkLen("xi", xi, 32); err != nil {
		return
	}
	pk, sk = make([]byte, p.PublicKeySize()), make([]byte, p.PrivateKeySize())
	C.cpq_mldsa_keygen(C.int(p), cptr(pk), cptr(sk), cptr(xi))
	return pk, sk, nil
}

// GenerateKey is FIPS 204 Algorithm 1. rand == nil means crypto/rand.Reader.
func (p MlDsaParam) GenerateKey(rand io.Reader) (pk, sk []byte, err error) {
	xi := make([]byte, 32)
	defer wipe(xi)
	if err = fillRandom(rand, xi); err != nil {
		return nil, nil, err
	}
	return p.KeygenInternal(xi)
}

func (p MlDsaParam) sign(mode C.int, sk, msg, ctx []byte, opts *SignerOpts) ([]byte, error) {
	if err := checkLen("private key", sk, p.PrivateKeySize()); err != nil {
		return nil, err
	}
	if err := checkCtx(ctx); err != nil {
		return nil, err
	}
	if mode == C.CPQ_DSA_MU {
		if err := checkLen("mu", msg, MlDsaMuSize); err != nil {
			return nil, err
		}
	}
	rnd, _, err := opts.randomness(32)
	if err != nil {
		return nil, err
	}
	defer wipe(rnd)
	sig := make([]byte, p.SignatureSize())
	if !bool(C.cpq_mldsa_sign(C.int(p), mode, cptr(sig), cptr(sk), cptr(msg), clen(msg), cptr(ctx), clen(ctx), cptr(rnd))) {
		return nil, ErrSigningFailed
	}
	return sig, nil
}

// Sign is FIPS 204 Algorithm 2 over msg with context ctx. A nil opts signs hedged with crypto/rand.
func (p MlDsaParam) Sign(sk, msg, ctx []byte, opts *SignerOpts) ([]byte, error) {
	return p.sign(C.CPQ_DSA_PURE, sk, msg, ctx, opts)
}

// SignInternal is FIPS 204 Algorithm 7 over the raw message.
func (p MlDsaParam) SignInternal(sk, msg []byte, opts *SignerOpts) ([]byte, error) {
	return p.sign(C.CPQ_DSA_INTERNAL, sk, msg, nil, opts)
}

// SignMu signs an externally computed 64-byte message representative mu.
func (p MlDsaParam) SignMu(sk, mu []byte, opts *SignerOpts) ([]byte, error) {
	return p.sign(C.CPQ_DSA_MU, sk, mu, nil, opts)
}

func (p MlDsaParam) verify(mode C.int, pk, msg, ctx, sig []byte) bool {
	if !p.valid() || len(pk) != p.PublicKeySize() || len(sig) != p.SignatureSize() || len(ctx) > 255 ||
		(mode == C.CPQ_DSA_MU && len(msg) != MlDsaMuSize) {
		return false
	}
	return bool(C.cpq_mldsa_verify(C.int(p), mode, cptr(pk), cptr(msg), clen(msg), cptr(ctx), clen(ctx), cptr(sig)))
}

// Verify is FIPS 204 Algorithm 3. It returns false for any invalid or malformed input.
func (p MlDsaParam) Verify(pk, msg, ctx, sig []byte) bool {
	return p.verify(C.CPQ_DSA_PURE, pk, msg, ctx, sig)
}

// VerifyInternal is FIPS 204 Algorithm 8 over the raw message.
func (p MlDsaParam) VerifyInternal(pk, msg, sig []byte) bool {
	return p.verify(C.CPQ_DSA_INTERNAL, pk, msg, nil, sig)
}

// VerifyMu verifies a signature over an external 64-byte mu.
func (p MlDsaParam) VerifyMu(pk, mu, sig []byte) bool {
	return p.verify(C.CPQ_DSA_MU, pk, mu, nil, sig)
}
