//go:build !clever_pq_no_mldsa

package cleverpq

import (
	"bytes"
	"fmt"
	"testing"
)

func TestMlDsa(t *testing.T) {
	for _, p := range []MlDsaParam{MlDsa44, MlDsa65, MlDsa87} {
		pk, sk, err := p.GenerateKey(nil)
		if err != nil {
			t.Fatal(err)
		}
		msg, ctx := []byte("msg"), []byte("ctx")
		sig, err := p.Sign(sk, msg, ctx, nil)
		if err != nil || !p.Verify(pk, msg, ctx, sig) {
			t.Fatalf("%v: %v", p, err)
		}
		if p.Verify(pk, []byte("msG"), ctx, sig) || p.Verify(pk, msg, nil, sig) || p.Verify(pk, msg, ctx, flip(sig, 5)) || p.Verify(pk, msg, ctx, sig[1:]) {
			t.Fatalf("%v: tampered signature accepted", p)
		}
		d1, _ := p.Sign(sk, nil, nil, &SignerOpts{Deterministic: true})
		d2, _ := p.Sign(sk, nil, nil, &SignerOpts{Deterministic: true})
		if !bytes.Equal(d1, d2) || !p.Verify(pk, nil, nil, d1) {
			t.Fatalf("%v: deterministic", p)
		}
		is, _ := p.SignInternal(sk, msg, nil)
		mu := bytes.Repeat([]byte{7}, 64)
		ms, _ := p.SignMu(sk, mu, nil)
		if !p.VerifyInternal(pk, msg, is) || !p.VerifyMu(pk, mu, ms) || p.VerifyMu(pk, mu[1:], ms) {
			t.Fatalf("%v: internal/mu", p)
		}
		for _, v := range loadVectors(t, fmt.Sprintf("mldsa%s_keygen.vec", p.String()[7:])) {
			pk, sk, _ := p.KeygenInternal(unhex(t, v, "seed"))
			if !bytes.Equal(pk, unhex(t, v, "pk")) || !bytes.Equal(sk, unhex(t, v, "sk")) {
				t.Fatalf("%v keyGen tcId=%s", p, v["tcId"])
			}
		}
	}
}
