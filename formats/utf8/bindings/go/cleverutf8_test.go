package utf8

import (
	"errors"
	"strings"
	"testing"
	"unicode/utf16"
	stdutf8 "unicode/utf8"
)

func TestValid(t *testing.T) {
	for _, s := range []string{"", "abc", "aé€😀", "\x00", "\U0010ffff", strings.Repeat("é", 1000)} {
		n, err := Count([]byte(s))
		u, err2 := UTF16Len([]byte(s))
		if !Valid([]byte(s)) || err != nil || err2 != nil || n != stdutf8.RuneCountInString(s) ||
			u != len(utf16.Encode([]rune(s))) {
			t.Errorf("%.20q: %d %v, %d %v", s, n, err, u, err2)
		}
	}
	if err := Validate(nil); err != nil {
		t.Error(err)
	}
}

func TestInvalid(t *testing.T) {
	for s, want := range map[string]Error{"ab\xff": {1, 2}, "\xe2\x82": {2, 0}, "a\x80": {3, 1},
		"\xc0\xaf": {4, 0}, "\xf4\x90\x80\x80": {5, 0}, "xyz\xed\xa0\x80": {6, 3}} {
		_, err1 := Count([]byte(s))
		_, err2 := UTF16Len([]byte(s))
		for _, err := range []error{Validate([]byte(s)), err1, err2} {
			var e *Error
			if !errors.As(err, &e) || *e != want {
				t.Errorf("%q: %v, want %v", s, err, want)
			}
		}
	}
}

func TestAgainstStandardLibrary(t *testing.T) {
	base := []byte("aé€😀 plain text, then ünï")
	for i := range base {
		for b := 0; b < 256; b++ {
			v := append([]byte(nil), base...)
			v[i] = byte(b)
			if Valid(v) != stdutf8.Valid(v) {
				t.Fatalf("%q", v)
			}
		}
	}
}
