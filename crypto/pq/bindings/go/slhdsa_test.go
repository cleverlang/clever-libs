//go:build !clever_pq_no_slhdsa

package cleverpq

import (
	"bytes"
	"errors"
	"fmt"
	"testing"
)

func TestSlhDsaRoundTripAndTamper(t *testing.T) {
	for _, p := range SlhDsaParams() {
		p := p
		t.Run(p.String(), func(t *testing.T) {
			t.Parallel()
			n := p.N()
			msg, ctx := []byte("clever-pq go binding"), []byte("ctx")
			pk, sk, err := p.GenerateKey(nil)
			if err != nil {
				t.Fatal(err)
			}
			if len(pk) != 2*n || len(sk) != 4*n || !bytes.Equal(sk[2*n:], pk) {
				t.Fatal("bad key layout")
			}

			sig, err := p.Sign(sk, msg, ctx, nil) // hedged, crypto/rand
			if err != nil || len(sig) != p.SignatureSize() {
				t.Fatalf("Sign: %v (len %d)", err, len(sig))
			}
			if !p.Verify(pk, msg, ctx, sig) {
				t.Fatal("valid signature rejected")
			}

			// Tamper rejection.
			bad := map[string]bool{
				"message":       p.Verify(pk, []byte("clever-pq go bindinG"), ctx, sig),
				"context":       p.Verify(pk, msg, []byte("ctX"), sig),
				"no context":    p.Verify(pk, msg, nil, sig),
				"PK.seed":       p.Verify(flip(pk, 0), msg, ctx, sig),
				"PK.root":       p.Verify(flip(pk, len(pk)-1), msg, ctx, sig),
				"sig first":     p.Verify(pk, msg, ctx, flip(sig, 0)),
				"sig middle":    p.Verify(pk, msg, ctx, flip(sig, len(sig)/2)),
				"sig last":      p.Verify(pk, msg, ctx, flip(sig, len(sig)-1)),
				"short sig":     p.Verify(pk, msg, ctx, sig[:len(sig)-1]),
				"long sig":      p.Verify(pk, msg, ctx, append(bytes.Clone(sig), 0)),
				"short pk":      p.Verify(pk[:len(pk)-1], msg, ctx, sig),
				"long ctx":      p.Verify(pk, msg, make([]byte, 256), sig),
				"as internal":   p.VerifyInternal(pk, msg, sig),
				"nil signature": p.Verify(pk, msg, ctx, nil),
			}
			for what, ok := range bad {
				if ok {
					t.Errorf("tampered %s accepted", what)
				}
			}

			// Deterministic and explicit randomness.
			d1, _ := p.Sign(sk, msg, ctx, &SignerOpts{Deterministic: true})
			d2, _ := p.Sign(sk, msg, ctx, &SignerOpts{Deterministic: true})
			if !bytes.Equal(d1, d2) || !p.Verify(pk, msg, ctx, d1) {
				t.Fatal("deterministic signing")
			}
			r := bytes.Repeat([]byte{0xa5}, n)
			h, err := p.Sign(sk, msg, ctx, &SignerOpts{Randomness: r})
			if err != nil || bytes.Equal(h, d1) || !p.Verify(pk, msg, ctx, h) {
				t.Fatalf("hedged signing: %v", err)
			}

			// Hardened == plain; refuses an inconsistent key.
			hh, err := p.SignHardened(sk, msg, ctx, &SignerOpts{Randomness: r})
			if err != nil || !bytes.Equal(hh, h) {
				t.Fatalf("SignHardened: %v", err)
			}
			if _, err := p.SignHardened(flip(sk, len(sk)-1), msg, ctx, nil); !errors.Is(err, ErrFaultDetected) {
				t.Fatalf("SignHardened with corrupt key: %v", err)
			}

			// Internal interface.
			is, err := p.SignInternal(sk, msg, nil)
			if err != nil || !p.VerifyInternal(pk, msg, is) || p.Verify(pk, msg, nil, is) {
				t.Fatalf("internal: %v", err)
			}

			// HashSLH-DSA, rotating through the 12 hashes (all 12 are covered by ACVP).
			ph := PreHash(int(p)%12 + 1)
			ps, err := p.SignPrehash(sk, msg, ctx, ph, nil)
			if err != nil || !p.VerifyPrehash(pk, msg, ctx, ph, ps) {
				t.Fatalf("prehash %v: %v", ph, err)
			}
			if p.VerifyPrehash(pk, msg, ctx, ph%12+1, ps) || p.Verify(pk, msg, ctx, ps) || p.VerifyPrehash(pk, msg, ctx, 0, ps) {
				t.Fatal("prehash signature accepted under the wrong hash/mode")
			}
			if _, err := p.SignPrehash(sk, msg, ctx, 13, nil); !errors.Is(err, ErrUnknownName) {
				t.Fatalf("invalid pre-hash: %v", err)
			}

			// Edge cases: empty message/context (nil and empty slices), maximal context.
			e, err := p.Sign(sk, nil, nil, nil)
			if err != nil || !p.Verify(pk, []byte{}, []byte{}, e) {
				t.Fatalf("empty message: %v", err)
			}
			big := bytes.Repeat([]byte{0x5a}, 255)
			bs, err := p.Sign(sk, msg, big, nil)
			if err != nil || !p.Verify(pk, msg, big, bs) {
				t.Fatalf("255-byte context: %v", err)
			}

			// Input validation.
			if _, err := p.Sign(sk, msg, make([]byte, 256), nil); !errors.Is(err, ErrContextTooLong) {
				t.Fatalf("256-byte context: %v", err)
			}
			if _, err := p.Sign(sk[1:], msg, nil, nil); !errors.Is(err, ErrInvalidLength) {
				t.Fatalf("short key: %v", err)
			}
			if _, err := p.Sign(sk, msg, nil, &SignerOpts{Randomness: r[1:]}); !errors.Is(err, ErrInvalidLength) {
				t.Fatalf("short randomness: %v", err)
			}
		})
	}
}

// TestSlhDsaACVP runs every keyGen and sigVer case and one sigGen case per test group.
func TestSlhDsaACVP(t *testing.T) {
	for _, p := range SlhDsaParams() {
		p := p
		t.Run(p.String(), func(t *testing.T) {
			t.Parallel()
			for _, v := range loadVectors(t, "slhdsa/"+p.Tag()+"_keygen.vec") {
				pk, sk, err := p.KeygenInternal(unhex(t, v, "skSeed"), unhex(t, v, "skPrf"), unhex(t, v, "pkSeed"))
				if err != nil || !bytes.Equal(pk, unhex(t, v, "pk")) || !bytes.Equal(sk, unhex(t, v, "sk")) {
					t.Fatalf("keyGen tcId=%s: %v", v["tcId"], err)
				}
			}
			seen := map[string]bool{}
			for _, v := range loadVectors(t, "slhdsa/"+p.Tag()+"_siggen.vec") {
				if seen[v["tgId"]] {
					continue
				}
				seen[v["tgId"]] = true
				opts := &SignerOpts{Deterministic: true}
				if v["deterministic"] == "0" {
					opts = &SignerOpts{Randomness: unhex(t, v, "addrnd")}
				}
				sk, msg, ctx := unhex(t, v, "sk"), unhex(t, v, "message"), unhex(t, v, "context")
				var sig []byte
				var err error
				switch {
				case v["interface"] == "internal":
					sig, err = p.SignInternal(sk, msg, opts)
				case v["preHash"] == "pure":
					sig, err = p.Sign(sk, msg, ctx, opts)
				default:
					ph, perr := ParsePreHash(v["hashAlg"])
					if perr != nil {
						t.Fatal(perr)
					}
					sig, err = p.SignPrehash(sk, msg, ctx, ph, opts)
				}
				if err != nil || !bytes.Equal(sig, unhex(t, v, "signature")) {
					t.Fatalf("sigGen tcId=%s (%s %s): %v", v["tcId"], v["interface"], v["hashAlg"], err)
				}
			}
			gated := 0
			for _, v := range loadVectors(t, "slhdsa/"+p.Tag()+"_sigver.vec") {
				pk, msg, ctx, sig := unhex(t, v, "pk"), unhex(t, v, "message"), unhex(t, v, "context"), unhex(t, v, "signature")
				if len(sig) != p.SignatureSize() {
					gated++
				}
				var got bool
				switch {
				case v["interface"] == "internal":
					got = p.VerifyInternal(pk, msg, sig)
				case v["preHash"] == "pure":
					got = p.Verify(pk, msg, ctx, sig)
				default:
					ph, _ := ParsePreHash(v["hashAlg"])
					got = p.VerifyPrehash(pk, msg, ctx, ph, sig)
				}
				if got != (v["testPassed"] == "1") {
					t.Fatalf("sigVer tcId=%s (%s): got %v", v["tcId"], v["reason"], got)
				}
			}
			if gated == 0 {
				t.Fatal("expected wrong-length sigVer cases")
			}
		})
	}
}

func TestSlhDsaNames(t *testing.T) {
	for _, p := range SlhDsaParams() {
		for _, s := range []string{p.String(), p.Tag()} {
			if q, err := ParseSlhDsaParam(s); err != nil || q != p {
				t.Fatalf("ParseSlhDsaParam(%q) = %v, %v", s, q, err)
			}
		}
	}
	if _, err := ParseSlhDsaParam("sha2_512s"); !errors.Is(err, ErrUnknownName) {
		t.Fatal(err)
	}
	for ph := PreHash(1); ph <= 12; ph++ {
		if q, err := ParsePreHash(ph.String()); err != nil || q != ph {
			t.Fatalf("ParsePreHash(%q)", ph.String())
		}
	}
}

func ExampleSlhDsaParam() {
	p := SlhDsaSHA2_128f
	pk, sk, _ := p.GenerateKey(nil)
	sig, _ := p.Sign(sk, []byte("hello"), nil, nil) // hedged with crypto/rand
	fmt.Println(p, len(sig), p.Verify(pk, []byte("hello"), nil, sig))
	// Output: SLH-DSA-SHA2-128f 17088 true
}
