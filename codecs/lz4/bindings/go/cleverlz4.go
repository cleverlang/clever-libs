// Package lz4 compresses and decompresses LZ4 blocks and frames, over the clever-lz4 library
// (pure CleverLang).
package lz4

// #include "clever_lz4.h"
import "C"

import (
	"fmt"
	"math"
)

const (
	errBlockSize   = 2
	errSrcTooLarge = 10
	errDstTooSmall = 11
)

// Error is an LZ4F_errorCodes value.
type Error int

func (e Error) Error() string {
	why, ok := map[Error]string{2: "bad block size", 3: "bad block mode", 4: "bad parameter",
		5: "bad level", 6: "wrong header version", 7: "wrong block checksum",
		8: "reserved flag set", 10: "input too large", 11: "output too large",
		12: "incomplete frame header", 13: "not an LZ4 frame", 14: "wrong frame size",
		16: "decompression failed", 17: "wrong header checksum",
		18: "wrong content checksum"}[e]
	if !ok {
		why = "error"
	}
	return fmt.Sprintf("lz4: %s (%d)", why, int(e))
}

func check(r C.uint64_t) (int, error) {
	if C.clever_lz4_is_error(r) {
		return 0, Error(C.clever_lz4_error_code(r))
	}
	return int(r), nil
}

func ptr(b []byte) (*C.uint8_t, C.uint64_t) {
	if len(b) == 0 {
		b = []byte{0} // never pass a nil pointer
		return (*C.uint8_t)(&b[0]), 0
	}
	return (*C.uint8_t)(&b[0]), C.uint64_t(len(b))
}

func clamp(level int) int { return max(-math.MaxInt32, min(level, 12)) }

// CompressBlock returns one raw LZ4 block. Levels 3 to 12 use LZ4-HC; below, the fast
// compressor (level -k: acceleration k + 1). The block does not record its size.
func CompressBlock(src []byte, level int) ([]byte, error) {
	bound := int(C.clever_lz4_compress_bound(C.uint64_t(len(src))))
	if bound == 0 {
		return nil, Error(errSrcTooLarge)
	}
	level = clamp(level)
	dst := make([]byte, bound)
	d, dn := ptr(dst)
	s, sn := ptr(src)
	var r C.uint64_t
	if level >= 3 {
		w, wn := ptr(make([]byte, int(C.clever_lz4_ws_size_hc())))
		r = C.clever_lz4_compress_hc_ws(s, sn, d, dn, C.int32_t(level), w, wn)
	} else {
		w, wn := ptr(make([]byte, int(C.clever_lz4_ws_size_fast())))
		r = C.clever_lz4_compress_fast_ws(s, sn, d, dn, C.uint64_t(1+max(0, -level)), w, wn)
	}
	n, err := check(r)
	if err != nil {
		return nil, err
	}
	return dst[:n], nil
}

// DecompressBlock returns the content of one raw block, which must fit in maxSize bytes.
func DecompressBlock(src []byte, maxSize int) ([]byte, error) {
	dst := make([]byte, max(maxSize, 0))
	s, sn := ptr(src)
	d, dn := ptr(dst)
	n, err := check(C.clever_lz4_decompress_safe(s, sn, d, dn))
	if err != nil {
		return nil, err
	}
	return dst[:n], nil
}

// FrameOptions says how CompressFrame writes a frame. The zero value is level 0, 64 KiB
// linked blocks, no checksum, and the content size recorded.
type FrameOptions struct {
	Level             int // 3 to 12: LZ4-HC; below: the fast compressor
	BlockSizeID       int // 4 (64 KiB) to 7 (4 MiB); 0 selects 4
	IndependentBlocks bool
	BlockChecksum     bool
	ContentChecksum   bool
	OmitSize          bool // do not record the content size in the header
}

// Compress returns one LZ4 frame that records its content size.
func Compress(src []byte, level int) ([]byte, error) {
	return CompressFrame(src, FrameOptions{Level: level})
}

// CompressFrame returns one LZ4 frame, byte for byte LZ4F_compressFrame's.
func CompressFrame(src []byte, o FrameOptions) ([]byte, error) {
	if o.BlockSizeID != 0 && (o.BlockSizeID < 4 || o.BlockSizeID > 7) {
		return nil, Error(errBlockSize)
	}
	level, id := C.int32_t(clamp(o.Level)), C.uint64_t(o.BlockSizeID)
	var opts C.uint64_t
	for i, set := range []bool{o.IndependentBlocks, o.BlockChecksum, o.ContentChecksum, !o.OmitSize} {
		if set {
			opts |= 1 << i
		}
	}
	bound, err := check(C.clever_lz4f_compress_bound(C.uint64_t(len(src)), id, opts))
	if err != nil {
		return nil, err
	}
	size, err := check(C.clever_lz4f_ws_size(level))
	if err != nil {
		return nil, err
	}
	dst := make([]byte, bound)
	d, dn := ptr(dst)
	s, sn := ptr(src)
	w, wn := ptr(make([]byte, size))
	n, err := check(C.clever_lz4f_compress_ws(d, dn, s, sn, level, id, opts, w, wn))
	if err != nil {
		return nil, err
	}
	return dst[:n], nil
}

// Decompress returns the content of every frame of src. More than maxSize bytes is Error 11.
func Decompress(src []byte, maxSize int) ([]byte, error) {
	maxSize = max(maxSize, 0)
	s, sn := ptr(src)
	// The declared size is untrusted: a first guess, capped by maxSize.
	size, err := check(C.clever_lz4f_content_size(s, sn))
	if err != nil || size == 0 {
		size = 4 * len(src)
	}
	if size < 0 {
		size = maxSize
	}
	for size = min(size, maxSize); ; size = min(max(4*size, 1<<16), maxSize) {
		dst := make([]byte, size)
		d, dn := ptr(dst)
		n, err := check(C.clever_lz4f_decompress(d, dn, s, sn))
		if err == nil {
			return dst[:n], nil
		}
		if err != Error(errDstTooSmall) || size == maxSize {
			return nil, err
		}
	}
}
