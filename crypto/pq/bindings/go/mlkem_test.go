//go:build !clever_pq_no_mlkem

package cleverpq

import (
	"bytes"
	"errors"
	"testing"
)

func TestMlKem(t *testing.T) {
	for i, p := range []MlKemParam{MlKem768, MlKem1024} {
		ek, dk, err := p.GenerateKey(nil)
		if err != nil {
			t.Fatal(err)
		}
		ct, ss, err := p.Encapsulate(ek, nil)
		if err != nil {
			t.Fatal(err)
		}
		ss2, err := p.Decapsulate(dk, ct)
		if err != nil || !bytes.Equal(ss, ss2) {
			t.Fatalf("%v round trip: %v", p, err)
		}
		if ss3, _ := p.Decapsulate(dk, flip(ct, 0)); bytes.Equal(ss3, ss) {
			t.Fatalf("%v: tampered ciphertext gave the same secret", p)
		}
		if _, _, err := p.Encapsulate(bytes.Repeat([]byte{0xff}, len(ek)), nil); !errors.Is(err, ErrInvalidKey) {
			t.Fatalf("%v: invalid ek: %v", p, err)
		}
		if _, err := p.Decapsulate(dk, ct[1:]); !errors.Is(err, ErrInvalidLength) {
			t.Fatalf("%v: short ct: %v", p, err)
		}
		tag := []string{"768", "1024"}[i]
		for _, v := range loadVectors(t, "mlkem"+tag+"_keygen.vec") {
			ek, dk, _ := p.KeygenInternal(unhex(t, v, "d"), unhex(t, v, "z"))
			if !bytes.Equal(ek, unhex(t, v, "ek")) || !bytes.Equal(dk, unhex(t, v, "dk")) {
				t.Fatalf("%v keyGen tcId=%s", p, v["tcId"])
			}
		}
		for _, v := range loadVectors(t, "mlkem"+tag+"_encapdecap.vec") {
			if v["function"] != "encapsulation" {
				continue
			}
			ct, ss, err := p.EncapsulateInternal(unhex(t, v, "ek"), unhex(t, v, "m"))
			if err != nil || !bytes.Equal(ct, unhex(t, v, "c")) || !bytes.Equal(ss, unhex(t, v, "k")) {
				t.Fatalf("%v encaps tcId=%s: %v", p, v["tcId"], err)
			}
		}
	}
}
