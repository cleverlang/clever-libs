package clevercsv

import (
	"bytes"
	"errors"
	"testing"
)

func must(t *testing.T, ok bool, what string) {
	t.Helper()
	if !ok {
		t.Error(what)
	}
}

func TestReads(t *testing.T) {
	table, err := Parse([]byte("\xef\xbb\xbfid,note\r\n1,\"a, \"\"b\"\"\"\r\n2,\r\n"))
	if err != nil {
		t.Fatal(err)
	}
	must(t, table.Records() == 3 && table.Width() == 2, "size")
	id, _ := table.Get(0, 0)
	note, _ := table.Get(1, 1)
	none, ok := table.Get(2, 1)
	must(t, string(id) == "id" && string(note) == `a, "b"` && ok && len(none) == 0, "fields")
	for _, at := range [][2]int{{3, 0}, {0, 2}, {-1, 0}, {0, -1}} {
		_, ok := table.Get(at[0], at[1])
		must(t, !ok, "outside")
	}
	empty, err := Parse(nil)
	must(t, err == nil && empty.Records() == 0, "empty")
	big, err := Parse(bytes.Repeat([]byte(",,,\n"), 100000))
	must(t, err == nil && big.Records() == 100000 && big.Width() == 4, "many fields")
}

func TestFlexible(t *testing.T) {
	table, err := ParseWith([]byte("a\n\n1;2;3\n\n4;5"), ';', Flexible|SkipBlank)
	if err != nil {
		t.Fatal(err)
	}
	must(t, table.Records() == 3 && len(table.Row(0)) == 1 && len(table.Row(1)) == 3 && len(table.Row(2)) == 2, "widths")
	must(t, string(table.Row(2)[1]) == "5", "last")
	empty, err := ParseWith(nil, ',', Flexible)
	must(t, err == nil && empty.Records() == 0 && empty.Row(0) == nil, "empty")
}

func TestErrors(t *testing.T) {
	bad := []byte("a,b\n1,\"2\"x\n")
	_, parsed := Parse(bad)
	for _, err := range []error{Validate(bad), parsed} {
		var e *Error
		must(t, errors.As(err, &e) && *e == Error{InvalidAfterQuote, 9, 1, 1}, "error")
	}
	must(t, Validate([]byte("a,b\n1,2\n")) == nil, "valid")
	must(t, ValidateWith([]byte("a"), '"', 0) != nil, "delimiter")
}

func TestFields(t *testing.T) {
	must(t, string(Unescape([]byte(`"b ""c"""`))) == `b "c"`, "unescape")
	for _, c := range []struct {
		field, want string
		flags       uint32
		only        bool
	}{{`a "b"`, `"a ""b"""`, 0, false}, {"", `""`, 0, true}, {"=1", "'=1", FormulaPrefix, false}} {
		got, err := WriteField([]byte(c.field), ',', c.flags, c.only)
		must(t, err == nil && string(got) == c.want, "write "+c.field)
	}
	_, err := WriteField([]byte("=1"), ',', FormulaReject, false)
	var e *Error
	must(t, errors.As(err, &e) && e.Kind == Formula, "formula")
	_, err = WriteField(nil, '\n', 0, false)
	must(t, err != nil, "delimiter")
}
