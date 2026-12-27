// Package json validates, parses, minifies and queries JSON, over the clever-json library
// (pure CleverLang).
package json

// #include "clever_json.h"
import "C"

import (
	"encoding/binary"
	"errors"
	"fmt"
	"math"
	"unsafe"
)

// Error is an error code of the clever-json README.
type Error int

// ErrNotFound: a query names no member or element.
const ErrNotFound = Error(15)

// ErrKind: a query does not fit the kind of the value.
var ErrKind = errors.New("json: wrong kind of value")

func (e Error) Error() string {
	why, ok := map[Error]string{1: "buffer too small", 2: "input too large", 3: "not UTF-8",
		4: "control character in a string", 5: "bad escape", 6: "lone surrogate",
		7: "unclosed string", 8: "syntax error", 9: "malformed number",
		10: "number out of range", 11: "malformed literal", 12: "nested too deeply",
		13: "malformed JSON Pointer", 14: "corrupted tape", 15: "not found"}[e]
	if !ok {
		why = "error"
	}
	return fmt.Sprintf("json: %s (%d)", why, int(e))
}

func check(r C.uint64_t) (int, error) {
	if C.clever_json_is_error(r) {
		return 0, Error(C.clever_json_error_code(r))
	}
	return int(r), nil
}

func bytesPtr(b []byte) (*C.uint8_t, C.uint64_t) {
	if len(b) == 0 {
		b = []byte{0} // never pass a nil pointer
		return (*C.uint8_t)(&b[0]), 0
	}
	return (*C.uint8_t)(&b[0]), C.uint64_t(len(b))
}

func wordsPtr(w []uint64) (*C.uint64_t, C.uint64_t) {
	return (*C.uint64_t)(unsafe.Pointer(&w[0])), C.uint64_t(len(w))
}

// scratch returns the structural index and the stack the library works in.
func scratch(n C.uint64_t) (idx []uint32, stack []uint64) {
	return make([]uint32, int(C.clever_json_idx_size(n))+1), make([]uint64, int(C.clever_json_stack_size()))
}

// Valid reports whether src is one RFC 8259 JSON text.
func Valid(src []byte) bool { return Validate(src) == nil }

// Validate returns nil if src is one JSON text, else the first Error.
func Validate(src []byte) error {
	p, n := bytesPtr(src)
	if n > C.clever_json_max_len() {
		return Error(2)
	}
	idx, stack := scratch(n)
	s, sn := wordsPtr(stack)
	code := C.clever_json_validate(p, n, (*C.uint32_t)(unsafe.Pointer(&idx[0])), C.uint64_t(len(idx)), s, sn)
	if code != 0 {
		return Error(code)
	}
	return nil
}

// Minify returns src without the whitespace outside strings. Like simdjson's minify it does
// not validate: call Validate first for untrusted text.
func Minify(src []byte) ([]byte, error) {
	p, n := bytesPtr(src)
	if n > C.clever_json_max_len() {
		return nil, Error(2)
	}
	out := make([]byte, int(C.clever_json_minify_size(n)))
	o, on := bytesPtr(out)
	size, err := check(C.clever_json_minify(p, n, o, on))
	if err != nil {
		return nil, err
	}
	return out[:size], nil
}

// Document is a parsed JSON text. It may be read from several goroutines.
type Document struct {
	tape []uint64
	strs []byte
	n    C.uint64_t
}

// Parse parses one JSON text. The document does not keep src.
func Parse(src []byte) (*Document, error) {
	n := C.uint64_t(len(src))
	if n > C.clever_json_max_len() {
		return nil, Error(2)
	}
	buf := make([]byte, len(src)+int(C.clever_json_padding()))
	copy(buf, src)
	idx, stack := scratch(n)
	d := &Document{make([]uint64, int(C.clever_json_tape_size(n))), make([]byte, int(C.clever_json_strs_size(n))), n}
	b, bn := bytesPtr(buf)
	t, tn := wordsPtr(d.tape)
	s, sn := bytesPtr(d.strs)
	k, kn := wordsPtr(stack)
	words, err := check(C.clever_json_parse(b, bn, n, (*C.uint32_t)(unsafe.Pointer(&idx[0])), C.uint64_t(len(idx)), t, tn, s, sn, k, kn))
	if err != nil {
		return nil, err
	}
	d.tape = d.tape[:words]
	return d, nil
}

// Root returns the value of the whole text.
func (d *Document) Root() Value { return Value{d, 1} }

// Pointer returns the value a JSON Pointer (RFC 6901) names, or ErrNotFound.
func (d *Document) Pointer(pointer string) (Value, error) {
	t, tn := wordsPtr(d.tape)
	s, sn := bytesPtr(d.strs)
	p, pn := bytesPtr([]byte(pointer))
	w, wn := bytesPtr(make([]byte, len(pointer)))
	return d.value(C.clever_json_pointer(t, tn, tn, s, sn, p, pn, w, wn))
}

// JSON returns the document as minified JSON.
func (d *Document) JSON() ([]byte, error) {
	out := make([]byte, int(C.clever_json_write_size(d.n)))
	t, tn := wordsPtr(d.tape)
	s, sn := bytesPtr(d.strs)
	o, on := bytesPtr(out)
	k, kn := wordsPtr(make([]uint64, int(C.clever_json_stack_size())))
	n, err := check(C.clever_json_write(t, tn, tn, s, sn, o, on, k, kn))
	if err != nil {
		return nil, err
	}
	return out[:n], nil
}

func (d *Document) value(r C.uint64_t) (Value, error) {
	at, err := check(r)
	if err != nil {
		return Value{}, err
	}
	return Value{d, at}, nil
}

func (d *Document) str(at int) string {
	b := d.strs[d.tape[at]&(1<<56-1):]
	return string(b[4 : 4+int(binary.LittleEndian.Uint32(b))])
}

// after returns the tape index after the value at at.
func (d *Document) after(at int) int {
	switch d.tape[at] >> 56 {
	case '{', '[':
		return int(uint32(d.tape[at]))
	case 'l', 'u', 'd':
		return at + 2
	}
	return at + 1
}

// Kind is the type of a Value.
type Kind string

const (
	Object Kind = "object"
	Array  Kind = "array"
	String Kind = "string"
	Number Kind = "number"
	Bool   Kind = "boolean"
	Null   Kind = "null"
)

// Value is one value of a Document. Only values a Document returned may be used.
type Value struct {
	d  *Document
	at int
}

func (v Value) tag() byte { return byte(v.d.tape[v.at] >> 56) }

func (v Value) Kind() Kind {
	switch v.tag() {
	case '{':
		return Object
	case '[':
		return Array
	case '"':
		return String
	case 't', 'f':
		return Bool
	case 'n':
		return Null
	}
	return Number
}

// Get returns the member key of an object (the first, if the key repeats), ErrNotFound, or
// ErrKind.
func (v Value) Get(key string) (Value, error) {
	if v.tag() != '{' {
		return Value{}, ErrKind
	}
	t, tn := wordsPtr(v.d.tape)
	s, sn := bytesPtr(v.d.strs)
	k, kn := bytesPtr([]byte(key))
	return v.d.value(C.clever_json_find(t, tn, tn, s, sn, C.uint64_t(v.at), k, kn))
}

// Index returns element i of an array, ErrNotFound, or ErrKind.
func (v Value) Index(i int) (Value, error) {
	if v.tag() != '[' {
		return Value{}, ErrKind
	}
	if i < 0 {
		return Value{}, ErrNotFound
	}
	t, tn := wordsPtr(v.d.tape)
	return v.d.value(C.clever_json_index(t, tn, tn, C.uint64_t(v.at), C.uint64_t(i)))
}

// Elements returns the elements of an array (none for any other value).
func (v Value) Elements() []Value {
	if v.tag() != '[' {
		return nil
	}
	var out []Value
	for at, end := v.at+1, v.d.after(v.at)-1; at < end; at = v.d.after(at) {
		out = append(out, Value{v.d, at})
	}
	return out
}

// Member is one member of an object.
type Member struct {
	Key   string
	Value Value
}

// Members returns the members of an object in order, repeated keys included (none for any
// other value).
func (v Value) Members() []Member {
	if v.tag() != '{' {
		return nil
	}
	var out []Member
	for at, end := v.at+1, v.d.after(v.at)-1; at < end; at = v.d.after(at + 1) {
		out = append(out, Member{v.d.str(at), Value{v.d, at + 1}})
	}
	return out
}

// Str returns the contents of a string; ok is false for any other value.
func (v Value) Str() (s string, ok bool) {
	if v.tag() != '"' {
		return "", false
	}
	return v.d.str(v.at), true
}

// Int64 returns an integer that fits; ok is false for any other value.
func (v Value) Int64() (n int64, ok bool) {
	if v.tag() != 'l' {
		return 0, false
	}
	return int64(v.d.tape[v.at+1]), true
}

// Interface returns the value as encoding/json's kinds of Go values, except that integers
// stay exact: map[string]any, []any, string, bool, nil, int64, uint64 (above int64's range)
// or float64. Of a repeated key the last value wins.
func (v Value) Interface() any {
	switch v.tag() {
	case '{':
		m := map[string]any{}
		for _, e := range v.Members() {
			m[e.Key] = e.Value.Interface()
		}
		return m
	case '[':
		a := []any{}
		for _, e := range v.Elements() {
			a = append(a, e.Interface())
		}
		return a
	case '"':
		return v.d.str(v.at)
	case 'l':
		return int64(v.d.tape[v.at+1])
	case 'u':
		return v.d.tape[v.at+1]
	case 'd':
		return math.Float64frombits(v.d.tape[v.at+1])
	case 't':
		return true
	case 'f':
		return false
	}
	return nil
}
