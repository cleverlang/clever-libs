// Package cleverpq binds clever-pq: formally verified, constant-time implementations of
// FIPS 205 SLH-DSA (all 12 parameter sets), FIPS 203 ML-KEM and FIPS 204 ML-DSA.
//
// The package compiles the single-file C amalgamation (dist/clever_pq.c) with cgo and the
// system C compiler. No Clever toolchain or other build tool is needed.
//
// Algorithm families can be compiled out with the build tags clever_pq_no_slhdsa,
// clever_pq_no_mlkem and clever_pq_no_mldsa, which is needed when building against a C
// source that does not export them.
package cleverpq

/*
#cgo CFLAGS: -O3 -w -DNDEBUG
#include <stdint.h>
*/
import "C"

import (
	"crypto/rand"
	"errors"
	"fmt"
	"io"
	"unsafe"
)

var (
	// ErrInvalidLength reports an input of the wrong size for the parameter set.
	ErrInvalidLength = errors.New("cleverpq: invalid length")
	// ErrContextTooLong reports a context string longer than 255 bytes.
	ErrContextTooLong = errors.New("cleverpq: context longer than 255 bytes")
	// ErrFaultDetected reports that the fault-hardened signer's self-check failed; no
	// signature is released.
	ErrFaultDetected = errors.New("cleverpq: fault detected while signing")
	// ErrSigningFailed reports that the signer returned failure.
	ErrSigningFailed = errors.New("cleverpq: signing failed")
	// ErrInvalidKey reports an ML-KEM key that failed the FIPS 203 input check.
	ErrInvalidKey = errors.New("cleverpq: key failed the FIPS 203 input check")
	// ErrUnknownName reports an unknown parameter-set or pre-hash name.
	ErrUnknownName = errors.New("cleverpq: unknown name")
)

// SignerOpts selects a signer's randomness. A nil *SignerOpts signs hedged with crypto/rand,
// which is the recommended default.
type SignerOpts struct {
	// Deterministic selects the deterministic variant (SLH-DSA: opt_rand = PK.seed;
	// ML-DSA: rnd = 0^32).
	Deterministic bool
	// Randomness supplies explicit hedging randomness (SLH-DSA: n bytes; ML-DSA: 32 bytes),
	// e.g. for known-answer tests.
	Randomness []byte
	// Rand is the source for hedging randomness when Randomness is nil.
	// Nil means crypto/rand.Reader.
	Rand io.Reader
}

// randomness resolves opts into (rnd, hedged) for an n-byte randomness input.
func (opts *SignerOpts) randomness(n int) ([]byte, bool, error) {
	rnd := make([]byte, n)
	if opts == nil {
		opts = &SignerOpts{}
	}
	switch {
	case opts.Deterministic:
		if opts.Randomness != nil {
			return nil, false, errors.New("cleverpq: SignerOpts sets both Deterministic and Randomness")
		}
		return rnd, false, nil
	case opts.Randomness != nil:
		if err := checkLen("randomness", opts.Randomness, n); err != nil {
			return nil, false, err
		}
		copy(rnd, opts.Randomness)
		return rnd, true, nil
	default:
		if err := fillRandom(opts.Rand, rnd); err != nil {
			return nil, false, err
		}
		return rnd, true, nil
	}
}

func fillRandom(r io.Reader, b []byte) error {
	if r == nil {
		r = rand.Reader
	}
	if _, err := io.ReadFull(r, b); err != nil {
		return fmt.Errorf("cleverpq: reading randomness: %w", err)
	}
	return nil
}

func checkLen(what string, b []byte, want int) error {
	if len(b) != want {
		return fmt.Errorf("%w: %s must be %d bytes, got %d", ErrInvalidLength, what, want, len(b))
	}
	return nil
}

func checkCtx(ctx []byte) error {
	if len(ctx) > 255 {
		return fmt.Errorf("%w (got %d)", ErrContextTooLong, len(ctx))
	}
	return nil
}

func wipe(b []byte) {
	for i := range b {
		b[i] = 0
	}
}

var oneByte [1]byte

// cptr returns a C pointer for b. Empty slices get a valid one-byte object, so C never
// sees a nil or dangling pointer.
func cptr(b []byte) *C.uint8_t {
	if len(b) == 0 {
		return (*C.uint8_t)(unsafe.Pointer(&oneByte[0]))
	}
	return (*C.uint8_t)(unsafe.Pointer(&b[0]))
}

func clen(b []byte) C.uint64_t { return C.uint64_t(len(b)) }
