package zstd

import (
	"bytes"
	"math/rand"
	"testing"
)

func TestRoundTrip(t *testing.T) {
	noise := make([]byte, 200_000)
	rand.New(rand.NewSource(1)).Read(noise)
	for _, data := range [][]byte{nil, []byte("a"), bytes.Repeat([]byte("hello "), 10_000),
		make([]byte, 1<<20), noise} {
		for _, level := range []int{0, 1, 3, 9, 19} {
			for _, f := range []func([]byte, int) ([]byte, error){Compress, CompressChecksum} {
				c, err := f(data, level)
				if err != nil {
					t.Fatal(err)
				}
				if n, ok, err := ContentSize(c); err != nil || !ok || n != uint64(len(data)) {
					t.Fatal(n, ok, err)
				}
				if d, err := Decompress(c, 1<<20); err != nil || !bytes.Equal(d, data) {
					t.Fatalf("level %d: %d bytes, %v", level, len(d), err)
				}
			}
		}
	}
}

func TestFramesAndMaxSize(t *testing.T) {
	a, _ := Compress([]byte("ab"), 3)
	b, _ := Compress(make([]byte, 300_000), 3)
	c := append(a, b...)
	if d, err := Decompress(c, 300_002); err != nil || len(d) != 300_002 {
		t.Error(len(d), err)
	}
	for _, n := range []int{-1, 0, 300_001} {
		if _, err := Decompress(c, n); err != Error(70) {
			t.Error(n, err)
		}
	}
}

func TestInvalid(t *testing.T) {
	c, _ := CompressChecksum(bytes.Repeat([]byte("hello "), 100), 3)
	flipped := bytes.Clone(c)
	flipped[len(c)-1] ^= 1
	if _, err := Decompress(flipped, 1<<20); err != Error(22) {
		t.Error(err)
	}
	for _, b := range [][]byte{[]byte("not zstd"), c[:len(c)-1], c[:10]} {
		if _, err := Decompress(b, 1<<20); err == nil {
			t.Errorf("%q", b)
		}
	}
	if _, _, err := ContentSize([]byte("not zstd")); err == nil {
		t.Error("ContentSize")
	}
	if _, err := Compress(nil, 20); err != Error(42) {
		t.Error(err)
	}
}
