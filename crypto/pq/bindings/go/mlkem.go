//go:build !clever_pq_no_mlkem

package cleverpq

/*
#include <stdbool.h>
#include <stdint.h>
typedef const uint8_t *cu8;
#define MLKEM_DECL(t) \
	void pq_mlkem##t##_keygen_internal(uint8_t *, uint8_t *, cu8, cu8); \
	void pq_mlkem##t##_encaps_internal(uint8_t *, uint8_t *, cu8, cu8); \
	void pq_mlkem##t##_decaps(uint8_t *, cu8, cu8); \
	bool pq_mlkem##t##_check_ek(cu8); \
	bool pq_mlkem##t##_check_dk(cu8);
MLKEM_DECL(768)
MLKEM_DECL(1024)

static void cpq_mlkem_keygen(int i, uint8_t *ek, uint8_t *dk, cu8 d, cu8 z) {
	(i ? pq_mlkem1024_keygen_internal : pq_mlkem768_keygen_internal)(ek, dk, d, z);
}
static void cpq_mlkem_encaps(int i, uint8_t *ct, uint8_t *ss, cu8 ek, cu8 m) {
	(i ? pq_mlkem1024_encaps_internal : pq_mlkem768_encaps_internal)(ct, ss, ek, m);
}
static void cpq_mlkem_decaps(int i, uint8_t *ss, cu8 dk, cu8 ct) {
	(i ? pq_mlkem1024_decaps : pq_mlkem768_decaps)(ss, dk, ct);
}
static bool cpq_mlkem_check_ek(int i, cu8 ek) {
	return (i ? pq_mlkem1024_check_ek : pq_mlkem768_check_ek)(ek);
}
static bool cpq_mlkem_check_dk(int i, cu8 dk) {
	return (i ? pq_mlkem1024_check_dk : pq_mlkem768_check_dk)(dk);
}
*/
import "C"

import (
	"fmt"
	"io"
)

// MlKemParam is a FIPS 203 ML-KEM parameter set.
type MlKemParam int

// ML-KEM parameter sets.
const (
	MlKem768 MlKemParam = iota
	MlKem1024
)

// MlKemSharedSecretSize is the shared secret length.
const MlKemSharedSecretSize = 32

func (p MlKemParam) mustValid() {
	if p != MlKem768 && p != MlKem1024 {
		panic(fmt.Sprintf("cleverpq: invalid MlKemParam %d", int(p)))
	}
}

// String returns "ML-KEM-768" or "ML-KEM-1024".
func (p MlKemParam) String() string {
	switch p {
	case MlKem768:
		return "ML-KEM-768"
	case MlKem1024:
		return "ML-KEM-1024"
	}
	return fmt.Sprintf("MlKemParam(%d)", int(p))
}

// EncapsulationKeySize is the encapsulation key length.
func (p MlKemParam) EncapsulationKeySize() int { p.mustValid(); return [2]int{1184, 1568}[p] }

// DecapsulationKeySize is the decapsulation key length.
func (p MlKemParam) DecapsulationKeySize() int { p.mustValid(); return [2]int{2400, 3168}[p] }

// CiphertextSize is the ciphertext length.
func (p MlKemParam) CiphertextSize() int { p.mustValid(); return [2]int{1088, 1568}[p] }

// KeygenInternal is FIPS 203 Algorithm 16: (ek, dk) from the 32-byte seeds d and z.
func (p MlKemParam) KeygenInternal(d, z []byte) (ek, dk []byte, err error) {
	if err = checkLen("d", d, 32); err != nil {
		return
	}
	if err = checkLen("z", z, 32); err != nil {
		return
	}
	ek, dk = make([]byte, p.EncapsulationKeySize()), make([]byte, p.DecapsulationKeySize())
	C.cpq_mlkem_keygen(C.int(p), cptr(ek), cptr(dk), cptr(d), cptr(z))
	return ek, dk, nil
}

// GenerateKey is FIPS 203 Algorithm 19. rand == nil means crypto/rand.Reader.
func (p MlKemParam) GenerateKey(rand io.Reader) (ek, dk []byte, err error) {
	seed := make([]byte, 64)
	defer wipe(seed)
	if err = fillRandom(rand, seed); err != nil {
		return nil, nil, err
	}
	return p.KeygenInternal(seed[:32], seed[32:])
}

// CheckEncapsulationKey is the FIPS 203 §7.2 input check.
func (p MlKemParam) CheckEncapsulationKey(ek []byte) bool {
	return len(ek) == p.EncapsulationKeySize() && bool(C.cpq_mlkem_check_ek(C.int(p), cptr(ek)))
}

// CheckDecapsulationKey is the FIPS 203 §7.3 input check.
func (p MlKemParam) CheckDecapsulationKey(dk []byte) bool {
	return len(dk) == p.DecapsulationKeySize() && bool(C.cpq_mlkem_check_dk(C.int(p), cptr(dk)))
}

// EncapsulateInternal is FIPS 203 Algorithm 17 with explicit 32-byte randomness m, after
// the §7.2 key check.
func (p MlKemParam) EncapsulateInternal(ek, m []byte) (ct, ss []byte, err error) {
	if err = checkLen("encapsulation key", ek, p.EncapsulationKeySize()); err != nil {
		return
	}
	if err = checkLen("m", m, 32); err != nil {
		return
	}
	if !p.CheckEncapsulationKey(ek) {
		return nil, nil, ErrInvalidKey
	}
	ct, ss = make([]byte, p.CiphertextSize()), make([]byte, MlKemSharedSecretSize)
	C.cpq_mlkem_encaps(C.int(p), cptr(ct), cptr(ss), cptr(ek), cptr(m))
	return ct, ss, nil
}

// Encapsulate is FIPS 203 Algorithm 20. rand == nil means crypto/rand.Reader.
func (p MlKemParam) Encapsulate(ek []byte, rand io.Reader) (ct, ss []byte, err error) {
	m := make([]byte, 32)
	defer wipe(m)
	if err = fillRandom(rand, m); err != nil {
		return nil, nil, err
	}
	return p.EncapsulateInternal(ek, m)
}

// Decapsulate is FIPS 203 Algorithm 21, after the §7.3 key check. A tampered ciphertext
// yields the implicit-rejection secret, not an error.
func (p MlKemParam) Decapsulate(dk, ct []byte) ([]byte, error) {
	if err := checkLen("decapsulation key", dk, p.DecapsulationKeySize()); err != nil {
		return nil, err
	}
	if err := checkLen("ciphertext", ct, p.CiphertextSize()); err != nil {
		return nil, err
	}
	if !p.CheckDecapsulationKey(dk) {
		return nil, ErrInvalidKey
	}
	ss := make([]byte, MlKemSharedSecretSize)
	C.cpq_mlkem_decaps(C.int(p), cptr(ss), cptr(dk), cptr(ct))
	return ss, nil
}
