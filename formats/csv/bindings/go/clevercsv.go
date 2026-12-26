// Package clevercsv reads and writes CSV (RFC 4180) with the CleverLang engine, over the C ABI of
// libclever_csv.
//
//	t, err := clevercsv.Parse([]byte("id,note\n1,\"a, \"\"b\"\"\"\n"))
//	note, ok := t.Get(1, 1) // a, "b"
package clevercsv

// #include "clever_csv.h"
import "C"

import (
	"bytes"
	"fmt"
	"unsafe"
)

// Flags of the reading functions, to be added up.
const (
	Lenient   = 1 // quotes inside unquoted fields, bytes after a closing quote
	Flexible  = 2 // records of different widths
	SkipBlank = 4 // blank lines are no records
	SkipBOM   = 8
	UTF8      = 16 // the input must be UTF-8
)

// Flags of the writing functions, to be added up.
const (
	QuoteAll      = 2
	FormulaReject = 4 // a field that a spreadsheet would run is an error
	FormulaPrefix = 8 // .. gets a ' before it
)

// Kind says what is wrong.
type Kind uint32

const (
	BadDelimiter      Kind = 2
	UnterminatedQuote Kind = 3
	UnexpectedQuote   Kind = 4
	InvalidAfterQuote Kind = 5
	InconsistentWidth Kind = 6
	InvalidUTF8       Kind = 7
	InputTooLarge     Kind = 11
	Formula           Kind = 0xFFFFFFFE // WriteField with FormulaReject
)

func (k Kind) String() string {
	switch k {
	case BadDelimiter:
		return "this byte cannot be a delimiter"
	case UnterminatedQuote:
		return "unterminated quote"
	case UnexpectedQuote:
		return "unexpected quote"
	case InvalidAfterQuote:
		return "invalid byte after a quote"
	case InconsistentWidth:
		return "inconsistent width"
	case InvalidUTF8:
		return "invalid UTF-8"
	case InputTooLarge:
		return "input too large"
	case Formula:
		return "the field is a formula"
	}
	return fmt.Sprintf("error %d of the engine", uint32(k))
}

// Error is what is wrong, and where; everything counts from 0.
type Error struct {
	Kind        Kind
	Offset      uint64 // in bytes
	Row, Column uint64
}

func (e *Error) Error() string {
	if e.Kind == BadDelimiter || e.Kind == Formula {
		return "csv: " + e.Kind.String()
	}
	return fmt.Sprintf("csv: %v at byte %d (record %d, field %d)", e.Kind, e.Offset, e.Row, e.Column)
}

type info [8]C.uint64_t

func (i *info) failed(code C.uint32_t) error {
	return &Error{Kind(code), uint64(i[4]), uint64(i[5]), uint64(i[6])}
}

func u8s(b []byte) (*C.uint8_t, C.uint64_t) {
	return (*C.uint8_t)(unsafe.Pointer(unsafe.SliceData(b))), C.uint64_t(len(b))
}

func u32s(b []uint32) (*C.uint32_t, C.uint64_t) {
	return (*C.uint32_t)(unsafe.Pointer(unsafe.SliceData(b))), C.uint64_t(len(b))
}

func count(data []byte, delimiter byte, flags uint32, i *info) error {
	in, n := u8s(data)
	if code := C.clever_csv_validate(in, n, C.uint8_t(delimiter), C.uint32_t(flags), nil, 0, &i[0], 8); code != 0 {
		return i.failed(code)
	}
	return nil
}

// Validate tells whether Parse would take the input; it is faster and makes no table.
func Validate(data []byte) error { return ValidateWith(data, ',', SkipBOM) }

// ValidateWith is Validate with another delimiter and other flags.
func ValidateWith(data []byte, delimiter byte, flags uint32) error {
	var i info
	return count(data, delimiter, flags, &i)
}

// Table is the input and four bytes a field.
type Table struct {
	data           []byte
	flags          uint32
	from           C.uint64_t
	records, width int
	ends, firsts   []uint32 // firsts: with Flexible, the number of the first field of each record
}

// Parse reads a whole input. The table keeps data, which must not change while it is in use.
func Parse(data []byte) (*Table, error) { return ParseWith(data, ',', SkipBOM) }

// ParseWith is Parse with another delimiter and other flags.
func ParseWith(data []byte, delimiter byte, flags uint32) (*Table, error) {
	var i info
	if err := count(data, delimiter, flags, &i); err != nil {
		return nil, err
	}
	in, n := u8s(data)
	most := uint64(C.clever_csv_index_size(n))
	// The engine writes whole blocks, so it wants more room than there are fields.
	room := min(most, uint64(max(i[0], i[1]))+1024)
	for {
		ends := make([]uint32, room)
		var firsts []uint32
		if flags&Flexible != 0 {
			firsts = make([]uint32, room)
		}
		e, en := u32s(ends)
		f, fn := u32s(firsts)
		code := C.clever_csv_index(in, n, C.uint8_t(delimiter), C.uint32_t(flags), nil, 0, e, en, f, fn, &i[0], 8)
		if code == 1 && room < most {
			room = most
			continue
		}
		if code != 0 {
			return nil, i.failed(code)
		}
		if firsts != nil {
			firsts = firsts[:i[1]]
		}
		return &Table{data, flags, i[3], int(i[1]), int(i[2]), ends[:i[0]], firsts}, nil
	}
}

// Records is the number of records, the header too if there is one.
func (t *Table) Records() int { return t.records }

// Width is the number of fields of every record; 0 with Flexible, see Columns.
func (t *Table) Width() int { return t.width }

func (t *Table) first(row int) int {
	if t.flags&Flexible == 0 {
		return row * t.width
	}
	if row < len(t.firsts) {
		return int(t.firsts[row])
	}
	return len(t.ends)
}

// Columns is the number of fields of one record; 0 when there is no such record.
func (t *Table) Columns(row int) int {
	if row < 0 || row >= t.records {
		return 0
	}
	return t.first(row+1) - t.first(row)
}

// Get gives the contents of a field, without its quotes, and whether there is one. The bytes are
// those of the input, unless the field holds doubled quotes.
func (t *Table) Get(row, col int) ([]byte, bool) {
	if col < 0 || col >= t.Columns(row) {
		return nil, false
	}
	in, n := u8s(t.data)
	e, en := u32s(t.ends)
	var span [3]C.uint64_t
	if !C.clever_csv_field(in, n, e, en, t.from, C.uint32_t(t.flags), C.uint64_t(t.first(row)+col),
		C.uint64_t(col), &span[0], 3) {
		return nil, false
	}
	end := span[0] + span[1]
	raw := t.data[span[0]:end:end]
	if span[2] != 0 {
		return Unescape(raw), true
	}
	return raw, true
}

// Row gives the fields of one record; nil when there is no such record.
func (t *Table) Row(row int) [][]byte {
	var out [][]byte
	for col := range t.Columns(row) {
		field, _ := t.Get(row, col)
		out = append(out, field)
	}
	return out
}

// Unescape gives the contents of a field that is given with the quotes around it.
func Unescape(raw []byte) []byte {
	out := make([]byte, len(raw))
	in, n := u8s(raw)
	o, on := u8s(out)
	return out[:C.clever_csv_unescape_field(in, n, o, on)]
}

// WriteField gives one field as CSV, quoted if it has to be. only: it is the only one of its record.
func WriteField(field []byte, delimiter byte, flags uint32, only bool) ([]byte, error) {
	if delimiter > 127 || bytes.IndexByte([]byte("\"\r\n"), delimiter) >= 0 {
		return nil, &Error{Kind: BadDelimiter}
	}
	in, n := u8s(field)
	d, f := C.uint8_t(delimiter), C.uint32_t(flags)
	out := make([]byte, C.clever_csv_field_size(in, n, C.bool(only), d, f))
	o, on := u8s(out)
	end := uint64(C.clever_csv_write_field(in, n, C.bool(only), d, f, o, on, 0))
	if end > uint64(len(out)) { // CSV_FORMULA or CSV_NO_ROOM
		return nil, &Error{Kind: Kind(uint32(end))}
	}
	return out[:end], nil
}
