// Package utf8 validates and counts UTF-8, over the clever-utf8 library (pure CleverLang).
package utf8

// #include "clever_utf8.h"
import "C"

import (
	"fmt"
	"unsafe"
)

// Error says why and where the input is not UTF-8.
type Error struct {
	Code     int // 1 header bits, 2 too short, 3 too long, 4 overlong, 5 too large, 6 surrogate
	Position int // the byte offset of the character in error
}

func (e *Error) Error() string {
	why := map[int]string{1: "header bits", 2: "too short", 3: "too long", 4: "overlong",
		5: "too large", 6: "surrogate"}[e.Code]
	return fmt.Sprintf("invalid UTF-8 at byte %d: %s", e.Position, why)
}

func check(r C.uint64_t) (int, error) {
	if C.clever_utf8_is_error(r) {
		return 0, &Error{int(C.clever_utf8_error_code(r)), int(C.clever_utf8_error_pos(r))}
	}
	return int(r), nil
}

func in(b []byte) (*C.uint8_t, C.uint64_t) {
	if len(b) == 0 {
		b = []byte{0} // never pass a nil pointer
		return (*C.uint8_t)(&b[0]), 0
	}
	return (*C.uint8_t)(&b[0]), C.uint64_t(len(b))
}

// Valid reports whether src is UTF-8.
func Valid(src []byte) bool { return Validate(src) == nil }

// Validate returns nil, or an *Error for the first error of src.
func Validate(src []byte) error {
	p, n := in(src)
	_, err := check(C.clever_utf8_validate(p, n))
	return err
}

// Count returns the number of code points of src. It uses four scratch bytes per input byte.
func Count(src []byte) (int, error) {
	out := make([]uint32, len(src)+1)
	p, n := in(src)
	return check(C.clever_utf8_to_utf32((*C.uint32_t)(unsafe.Pointer(&out[0])), n, p, n))
}

// UTF16Len returns the number of UTF-16 code units of src.
func UTF16Len(src []byte) (int, error) {
	if err := Validate(src); err != nil {
		return 0, err
	}
	p, n := in(src)
	return int(C.clever_utf16_len_from_utf8(p, n)), nil
}
