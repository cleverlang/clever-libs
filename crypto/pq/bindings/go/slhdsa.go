//go:build !clever_pq_no_slhdsa

package cleverpq

/*
#include <stdbool.h>
#include <stdint.h>

typedef const uint8_t *cu8;

#define SLH_SETS(X) \
	X(sha2_128s) X(sha2_128f) X(sha2_192s) X(sha2_192f) X(sha2_256s) X(sha2_256f) \
	X(shake_128s) X(shake_128f) X(shake_192s) X(shake_192f) X(shake_256s) X(shake_256f)

#define SLH_DECL(t) \
	void pq_slhdsa_##t##_keygen_internal(uint8_t *, uint8_t *, cu8, cu8, cu8); \
	void pq_slhdsa_##t##_sign_internal(uint8_t *, cu8, cu8, uint64_t, cu8, bool); \
	bool pq_slhdsa_##t##_sign(uint8_t *, cu8, cu8, uint64_t, cu8, uint64_t, cu8, bool); \
	bool pq_slhdsa_##t##_sign_hardened(uint8_t *, cu8, cu8, uint64_t, cu8, uint64_t, cu8, bool); \
	bool pq_slhdsa_##t##_sign_prehash(uint8_t *, cu8, cu8, uint64_t, cu8, uint64_t, uint8_t, cu8, bool); \
	bool pq_slhdsa_##t##_verify_internal(cu8, cu8, uint64_t, cu8); \
	bool pq_slhdsa_##t##_verify(cu8, cu8, uint64_t, cu8, uint64_t, cu8); \
	bool pq_slhdsa_##t##_verify_prehash(cu8, cu8, uint64_t, cu8, uint64_t, uint8_t, cu8);
SLH_SETS(SLH_DECL)

typedef struct {
	void (*keygen_internal)(uint8_t *, uint8_t *, cu8, cu8, cu8);
	void (*sign_internal)(uint8_t *, cu8, cu8, uint64_t, cu8, bool);
	bool (*sign)(uint8_t *, cu8, cu8, uint64_t, cu8, uint64_t, cu8, bool);
	bool (*sign_hardened)(uint8_t *, cu8, cu8, uint64_t, cu8, uint64_t, cu8, bool);
	bool (*sign_prehash)(uint8_t *, cu8, cu8, uint64_t, cu8, uint64_t, uint8_t, cu8, bool);
	bool (*verify_internal)(cu8, cu8, uint64_t, cu8);
	bool (*verify)(cu8, cu8, uint64_t, cu8, uint64_t, cu8);
	bool (*verify_prehash)(cu8, cu8, uint64_t, cu8, uint64_t, uint8_t, cu8);
} cpq_slh_fns;

#define SLH_ENTRY(t) { pq_slhdsa_##t##_keygen_internal, pq_slhdsa_##t##_sign_internal, \
	pq_slhdsa_##t##_sign, pq_slhdsa_##t##_sign_hardened, pq_slhdsa_##t##_sign_prehash, \
	pq_slhdsa_##t##_verify_internal, pq_slhdsa_##t##_verify, pq_slhdsa_##t##_verify_prehash },
static const cpq_slh_fns CPQ_SLH[12] = { SLH_SETS(SLH_ENTRY) };

enum { CPQ_INTERNAL = 0, CPQ_PURE = 1, CPQ_HARDENED = 2, CPQ_PREHASH = 3 };

// Lengths and indices are validated in Go before these are called.
static void cpq_slh_keygen(int i, uint8_t *pk, uint8_t *sk, cu8 a, cu8 b, cu8 c) {
	CPQ_SLH[i].keygen_internal(pk, sk, a, b, c);
}
static bool cpq_slh_sign(int i, int mode, uint8_t *sig, cu8 sk, cu8 msg, uint64_t msg_len,
                         cu8 ctx, uint64_t ctx_len, uint8_t ph, cu8 rnd, bool hedged) {
	const cpq_slh_fns *f = &CPQ_SLH[i];
	switch (mode) {
	case CPQ_INTERNAL: f->sign_internal(sig, sk, msg, msg_len, rnd, hedged); return true;
	case CPQ_PURE: return f->sign(sig, sk, msg, msg_len, ctx, ctx_len, rnd, hedged);
	case CPQ_HARDENED: return f->sign_hardened(sig, sk, msg, msg_len, ctx, ctx_len, rnd, hedged);
	default: return f->sign_prehash(sig, sk, msg, msg_len, ctx, ctx_len, ph, rnd, hedged);
	}
}
static bool cpq_slh_verify(int i, int mode, cu8 pk, cu8 msg, uint64_t msg_len, cu8 ctx,
                           uint64_t ctx_len, uint8_t ph, cu8 sig) {
	const cpq_slh_fns *f = &CPQ_SLH[i];
	switch (mode) {
	case CPQ_INTERNAL: return f->verify_internal(pk, msg, msg_len, sig);
	case CPQ_PURE: return f->verify(pk, msg, msg_len, ctx, ctx_len, sig);
	default: return f->verify_prehash(pk, msg, msg_len, ctx, ctx_len, ph, sig);
	}
}
*/
import "C"

import (
	"fmt"
	"io"
	"strings"
)

// SlhDsaParam is one of the 12 FIPS 205 SLH-DSA parameter sets.
type SlhDsaParam int

// The 12 SLH-DSA parameter sets (FIPS 205 Table 2).
const (
	SlhDsaSHA2_128s SlhDsaParam = iota
	SlhDsaSHA2_128f
	SlhDsaSHA2_192s
	SlhDsaSHA2_192f
	SlhDsaSHA2_256s
	SlhDsaSHA2_256f
	SlhDsaSHAKE_128s
	SlhDsaSHAKE_128f
	SlhDsaSHAKE_192s
	SlhDsaSHAKE_192f
	SlhDsaSHAKE_256s
	SlhDsaSHAKE_256f
)

var slhTags = [12]string{
	"sha2_128s", "sha2_128f", "sha2_192s", "sha2_192f", "sha2_256s", "sha2_256f",
	"shake_128s", "shake_128f", "shake_192s", "shake_192f", "shake_256s", "shake_256f",
}
var slhN = [6]int{16, 16, 24, 24, 32, 32}
var slhSig = [6]int{7856, 17088, 16224, 35664, 29792, 49856}

// SlhDsaParams returns all 12 parameter sets, SHA2 first.
func SlhDsaParams() []SlhDsaParam {
	out := make([]SlhDsaParam, 12)
	for i := range out {
		out[i] = SlhDsaParam(i)
	}
	return out
}

// ParseSlhDsaParam accepts "SLH-DSA-SHA2-128s", "sha2_128s", "SHAKE-256F", ...
func ParseSlhDsaParam(name string) (SlhDsaParam, error) {
	key := strings.ReplaceAll(strings.ToLower(strings.TrimSpace(name)), "-", "_")
	key = strings.TrimPrefix(key, "slh_dsa_")
	for i, t := range slhTags {
		if t == key {
			return SlhDsaParam(i), nil
		}
	}
	return 0, fmt.Errorf("%w: SLH-DSA parameter set %q", ErrUnknownName, name)
}

func (p SlhDsaParam) valid() bool { return p >= 0 && p < 12 }

func (p SlhDsaParam) mustValid() {
	if !p.valid() {
		panic(fmt.Sprintf("cleverpq: invalid SlhDsaParam %d", int(p)))
	}
}

// Tag is the C ABI tag, e.g. "sha2_128s".
func (p SlhDsaParam) Tag() string { p.mustValid(); return slhTags[p] }

// String returns the FIPS 205 name, e.g. "SLH-DSA-SHA2-128s".
func (p SlhDsaParam) String() string {
	if !p.valid() {
		return fmt.Sprintf("SlhDsaParam(%d)", int(p))
	}
	h, s, _ := strings.Cut(slhTags[p], "_")
	return "SLH-DSA-" + strings.ToUpper(h) + "-" + s
}

// N is the security parameter n in bytes (16, 24 or 32).
func (p SlhDsaParam) N() int { p.mustValid(); return slhN[p%6] }

// PublicKeySize is 2n.
func (p SlhDsaParam) PublicKeySize() int { return 2 * p.N() }

// PrivateKeySize is 4n.
func (p SlhDsaParam) PrivateKeySize() int { return 4 * p.N() }

// SignatureSize is the signature length in bytes.
func (p SlhDsaParam) SignatureSize() int { p.mustValid(); return slhSig[p%6] }

// KeygenInternal is FIPS 205 Algorithm 18: (pk, sk) from SK.seed, SK.prf, PK.seed (n bytes each).
func (p SlhDsaParam) KeygenInternal(skSeed, skPrf, pkSeed []byte) (pk, sk []byte, err error) {
	n := p.N()
	if err = checkLen("SK.seed", skSeed, n); err != nil {
		return
	}
	if err = checkLen("SK.prf", skPrf, n); err != nil {
		return
	}
	if err = checkLen("PK.seed", pkSeed, n); err != nil {
		return
	}
	pk, sk = make([]byte, 2*n), make([]byte, 4*n)
	C.cpq_slh_keygen(C.int(p), cptr(pk), cptr(sk), cptr(skSeed), cptr(skPrf), cptr(pkSeed))
	return pk, sk, nil
}

// GenerateKey is FIPS 205 Algorithm 21. rand == nil means crypto/rand.Reader.
func (p SlhDsaParam) GenerateKey(rand io.Reader) (pk, sk []byte, err error) {
	n := p.N()
	seed := make([]byte, 3*n)
	defer wipe(seed)
	if err = fillRandom(rand, seed); err != nil {
		return nil, nil, err
	}
	return p.KeygenInternal(seed[:n], seed[n:2*n], seed[2*n:])
}

func (p SlhDsaParam) sign(mode C.int, sk, msg, ctx []byte, ph PreHash, opts *SignerOpts) ([]byte, error) {
	if err := checkLen("private key", sk, p.PrivateKeySize()); err != nil {
		return nil, err
	}
	if err := checkCtx(ctx); err != nil {
		return nil, err
	}
	if mode == C.CPQ_PREHASH && !ph.valid() {
		return nil, fmt.Errorf("%w: pre-hash id %d", ErrUnknownName, uint8(ph))
	}
	rnd, hedged, err := opts.randomness(p.N())
	if err != nil {
		return nil, err
	}
	defer wipe(rnd)
	sig := make([]byte, p.SignatureSize())
	ok := C.cpq_slh_sign(C.int(p), mode, cptr(sig), cptr(sk), cptr(msg), clen(msg), cptr(ctx), clen(ctx),
		C.uint8_t(ph), cptr(rnd), C.bool(hedged))
	if !bool(ok) {
		if mode == C.CPQ_HARDENED {
			return nil, ErrFaultDetected
		}
		return nil, ErrSigningFailed
	}
	return sig, nil
}

// Sign is FIPS 205 Algorithm 22 (pure SLH-DSA) over msg with context ctx (at most 255 bytes).
// A nil opts signs hedged with crypto/rand.
func (p SlhDsaParam) Sign(sk, msg, ctx []byte, opts *SignerOpts) ([]byte, error) {
	return p.sign(C.CPQ_PURE, sk, msg, ctx, 0, opts)
}

// SignHardened is Sign with fault detection: the signature is recomputed and verified before
// it is released. It returns ErrFaultDetected on a fault or an inconsistent private key.
func (p SlhDsaParam) SignHardened(sk, msg, ctx []byte, opts *SignerOpts) ([]byte, error) {
	return p.sign(C.CPQ_HARDENED, sk, msg, ctx, 0, opts)
}

// SignInternal is FIPS 205 Algorithm 19 over the raw message.
func (p SlhDsaParam) SignInternal(sk, msg []byte, opts *SignerOpts) ([]byte, error) {
	return p.sign(C.CPQ_INTERNAL, sk, msg, nil, 0, opts)
}

// SignPrehash is FIPS 205 Algorithm 23 (HashSLH-DSA). msg is the raw message; the library
// computes PH(msg) itself.
func (p SlhDsaParam) SignPrehash(sk, msg, ctx []byte, ph PreHash, opts *SignerOpts) ([]byte, error) {
	return p.sign(C.CPQ_PREHASH, sk, msg, ctx, ph, opts)
}

func (p SlhDsaParam) verify(mode C.int, pk, msg, ctx []byte, ph PreHash, sig []byte) bool {
	if !p.valid() || len(pk) != p.PublicKeySize() || len(sig) != p.SignatureSize() || len(ctx) > 255 ||
		(mode == C.CPQ_PREHASH && !ph.valid()) {
		return false
	}
	return bool(C.cpq_slh_verify(C.int(p), mode, cptr(pk), cptr(msg), clen(msg), cptr(ctx), clen(ctx),
		C.uint8_t(ph), cptr(sig)))
}

// Verify is FIPS 205 Algorithm 24. It returns false for any invalid or malformed input.
func (p SlhDsaParam) Verify(pk, msg, ctx, sig []byte) bool {
	return p.verify(C.CPQ_PURE, pk, msg, ctx, 0, sig)
}

// VerifyInternal is FIPS 205 Algorithm 20 over the raw message.
func (p SlhDsaParam) VerifyInternal(pk, msg, sig []byte) bool {
	return p.verify(C.CPQ_INTERNAL, pk, msg, nil, 0, sig)
}

// VerifyPrehash is FIPS 205 Algorithm 25 (HashSLH-DSA) over the raw message.
func (p SlhDsaParam) VerifyPrehash(pk, msg, ctx []byte, ph PreHash, sig []byte) bool {
	return p.verify(C.CPQ_PREHASH, pk, msg, ctx, ph, sig)
}

// PreHash selects the HashSLH-DSA pre-hash function; its value is the C ABI ph_id.
type PreHash uint8

// Pre-hash functions approved for HashSLH-DSA.
const (
	PreHashSHA2_256     PreHash = 1
	PreHashSHA2_512     PreHash = 2
	PreHashSHAKE128     PreHash = 3 // 256-bit output
	PreHashSHAKE256     PreHash = 4 // 512-bit output
	PreHashSHA2_224     PreHash = 5
	PreHashSHA2_384     PreHash = 6
	PreHashSHA2_512_224 PreHash = 7
	PreHashSHA2_512_256 PreHash = 8
	PreHashSHA3_224     PreHash = 9
	PreHashSHA3_256     PreHash = 10
	PreHashSHA3_384     PreHash = 11
	PreHashSHA3_512     PreHash = 12
)

var preHashNames = [13]string{"", "SHA2-256", "SHA2-512", "SHAKE-128", "SHAKE-256", "SHA2-224",
	"SHA2-384", "SHA2-512/224", "SHA2-512/256", "SHA3-224", "SHA3-256", "SHA3-384", "SHA3-512"}

func (ph PreHash) valid() bool { return ph >= 1 && ph <= 12 }

// String returns the ACVP name, e.g. "SHA2-512/256".
func (ph PreHash) String() string {
	if !ph.valid() {
		return fmt.Sprintf("PreHash(%d)", uint8(ph))
	}
	return preHashNames[ph]
}

// ParsePreHash accepts ACVP names such as "SHA2-256", "SHAKE-128" or "SHA3-512".
func ParsePreHash(name string) (PreHash, error) {
	for i := 1; i <= 12; i++ {
		if strings.EqualFold(preHashNames[i], strings.TrimSpace(name)) {
			return PreHash(i), nil
		}
	}
	return 0, fmt.Errorf("%w: pre-hash %q", ErrUnknownName, name)
}
