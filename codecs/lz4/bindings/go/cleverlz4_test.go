package lz4

import (
	"bytes"
	"math/rand"
	"testing"
)

func inputs() [][]byte {
	noise := make([]byte, 200_000)
	rand.New(rand.NewSource(1)).Read(noise)
	return [][]byte{nil, []byte("a"), bytes.Repeat([]byte("hello "), 10_000), make([]byte, 1<<20), noise}
}

func TestBlock(t *testing.T) {
	for _, data := range inputs() {
		for _, level := range []int{-5, 0, 3, 9, 12, 99} {
			c, err := CompressBlock(data, level)
			if err != nil {
				t.Fatal(err)
			}
			if d, err := DecompressBlock(c, len(data)); err != nil || !bytes.Equal(d, data) {
				t.Fatalf("level %d: %d bytes, %v", level, len(d), err)
			}
			if _, err := DecompressBlock(c, len(data)-1); len(data) > 0 && err == nil {
				t.Fatal("a short buffer was accepted")
			}
		}
	}
	if _, err := DecompressBlock([]byte("\xff\xff"), 100); err == nil {
		t.Error("an invalid block was accepted")
	}
}

func TestFrame(t *testing.T) {
	for _, data := range inputs() {
		for _, level := range []int{-5, 0, 3, 9, 12} {
			for _, o := range []FrameOptions{{Level: level}, {Level: level, OmitSize: true},
				{level, 7, true, true, true, false}} {
				c, err := CompressFrame(data, o)
				if err != nil {
					t.Fatal(err)
				}
				if d, err := Decompress(c, 1<<20); err != nil || !bytes.Equal(d, data) {
					t.Fatalf("%+v: %d bytes, %v", o, len(d), err)
				}
			}
		}
	}
}

func TestFramesAndMaxSize(t *testing.T) {
	a, _ := Compress([]byte("ab"), 0)
	b, _ := Compress(make([]byte, 300_000), 0)
	c := append(a, b...)
	if d, err := Decompress(c, 300_002); err != nil || len(d) != 300_002 {
		t.Error(len(d), err)
	}
	for _, n := range []int{-1, 0, 300_001} {
		if _, err := Decompress(c, n); err != Error(11) {
			t.Error(n, err)
		}
	}
}

func TestInvalid(t *testing.T) {
	c, _ := CompressFrame(bytes.Repeat([]byte("hello "), 100), FrameOptions{ContentChecksum: true})
	flipped := bytes.Clone(c)
	flipped[len(c)-1] ^= 1
	if _, err := Decompress(flipped, 1<<20); err != Error(18) {
		t.Error(err)
	}
	for _, b := range [][]byte{[]byte("not lz4!"), c[:len(c)-1], c[:5]} {
		if _, err := Decompress(b, 1<<20); err == nil {
			t.Errorf("%q", b)
		}
	}
	if _, err := CompressFrame(nil, FrameOptions{BlockSizeID: 3}); err != Error(2) {
		t.Error(err)
	}
}
