// Package zstd compresses and decompresses Zstandard frames, over the clever-zstd library
// (pure CleverLang).
package zstd

// #include "clever_zstd.h"
import "C"

import "fmt"

// DefaultLevel is the level that level 0 selects.
const DefaultLevel = 3

const (
	errPrefixUnknown  = 10
	errParameter      = 42
	errDstTooSmall    = 70
	contentSizeError  = 1<<64 - 2
	contentSizeAbsent = 1<<64 - 1
)

// Error is a ZSTD_ErrorCode.
type Error int

func (e Error) Error() string {
	why, ok := map[Error]string{10: "not a zstd frame", 14: "unsupported frame parameter",
		16: "window too large", 20: "corrupted data", 22: "wrong checksum",
		24: "bad literals header", 30: "corrupted dictionary", 32: "wrong dictionary",
		42: "parameter out of bound", 44: "table log too large", 66: "workspace too small",
		70: "output too large", 72: "truncated or wrong source size"}[e]
	if !ok {
		why = "error"
	}
	return fmt.Sprintf("zstd: %s (%d)", why, int(e))
}

func check(r C.uint64_t) (int, error) {
	if C.clever_zstd_is_error(r) {
		return 0, Error(C.clever_zstd_error_code(r))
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

// Compress returns one frame holding src, at level 1 to 19 (0: DefaultLevel).
func Compress(src []byte, level int) ([]byte, error) { return compress(src, level, false) }

// CompressChecksum is Compress with a content checksum in the frame.
func CompressChecksum(src []byte, level int) ([]byte, error) { return compress(src, level, true) }

func compress(src []byte, level int, checksum bool) ([]byte, error) {
	if level < 0 || level > 19 {
		return nil, Error(errParameter)
	}
	bound, err := check(C.clever_zstd_compress_bound(C.uint64_t(len(src))))
	if err != nil {
		return nil, err
	}
	size, err := check(C.clever_zstd_cctx_size(C.int32_t(level), C.uint64_t(len(src))))
	if err != nil {
		return nil, err
	}
	dst := make([]byte, bound)
	d, dn := ptr(dst)
	s, sn := ptr(src)
	w, wn := ptr(make([]byte, size))
	n, err := check(C.clever_zstd_compress_ws(d, dn, s, sn, C.int32_t(level), C.bool(checksum), w, wn))
	if err != nil {
		return nil, err
	}
	return dst[:n], nil
}

// ContentSize returns the content size the first frame of src declares; ok is false if it
// declares none.
func ContentSize(src []byte) (size uint64, ok bool, err error) {
	switch n := uint64(C.clever_zstd_get_frame_content_size(ptr(src))); n {
	case contentSizeAbsent:
		return 0, false, nil
	case contentSizeError:
		return 0, false, Error(errPrefixUnknown)
	default:
		return n, true, nil
	}
}

// Decompress returns the content of every frame of src. More than maxSize bytes is Error 70.
func Decompress(src []byte, maxSize int) ([]byte, error) {
	maxSize = max(maxSize, 0)
	size := 4 * len(src)
	// The declared size is untrusted: a first guess, capped by maxSize.
	if n, ok, _ := ContentSize(src); ok {
		size = int(min(n, uint64(maxSize)))
	}
	s, sn := ptr(src)
	w, wn := ptr(make([]byte, int(C.clever_zstd_dctx_size())))
	for size = min(size, maxSize); ; size = min(max(4*size, 1<<16), maxSize) {
		dst := make([]byte, size)
		d, dn := ptr(dst)
		n, err := check(C.clever_zstd_decompress_ws(d, dn, s, sn, w, wn))
		if err == nil {
			return dst[:n], nil
		}
		if err != Error(errDstTooSmall) || size == maxSize {
			return nil, err
		}
	}
}
