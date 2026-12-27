package json

import (
	stdjson "encoding/json"
	"math"
	"reflect"
	"strings"
	"testing"
)

const text = `{"a": [1, -2, 18446744073709551615, 1.5e300, true, false, null],
 "b": {"é\n": "x\u00e9\ud83d\ude00", "": {}}, "c/d": [], "e~f": [[[]], {"k": [0]}]}`

func deep(n int) string { return strings.Repeat("[", n) + strings.Repeat("]", n) }

func TestValidate(t *testing.T) {
	for _, s := range []string{text, "1", `""`, " [ ] ", deep(1024)} {
		if err := Validate([]byte(s)); err != nil || !Valid([]byte(s)) {
			t.Errorf("%.20q: %v", s, err)
		}
	}
	for s, want := range map[string]Error{"": 8, "[1,]": 8, "{} {}": 8, `"a`: 7, `"\x"`: 5,
		"01": 9, "1e999": 10, "nul": 11, deep(1025): 12, `"\ud800"`: 6, "\"\xff\"": 3} {
		if err := Validate([]byte(s)); err != want {
			t.Errorf("Validate(%.20q): %v, want %v", s, err, want)
		}
		if _, err := Parse([]byte(s)); err != want {
			t.Errorf("Parse(%.20q): %v, want %v", s, err, want)
		}
	}
}

func TestInterface(t *testing.T) {
	d, err := Parse([]byte(text))
	if err != nil {
		t.Fatal(err)
	}
	want := map[string]any{
		"a": []any{int64(1), int64(-2), uint64(math.MaxUint64), 1.5e300, true, false, nil},
		"b": map[string]any{"é\n": "xé😀", "": map[string]any{}}, "c/d": []any{},
		"e~f": []any{[]any{[]any{}}, map[string]any{"k": []any{int64(0)}}}}
	if got := d.Root().Interface(); !reflect.DeepEqual(got, want) {
		t.Errorf("%#v", got)
	}
	out, err := d.JSON()
	var a, b any
	if err != nil || stdjson.Unmarshal(out, &a) != nil || stdjson.Unmarshal([]byte(text), &b) != nil ||
		!reflect.DeepEqual(a, b) {
		t.Errorf("%s %v", out, err)
	}
}

func TestQuery(t *testing.T) {
	d, _ := Parse([]byte(text))
	root := d.Root()
	var keys []string
	for _, m := range root.Members() {
		keys = append(keys, m.Key)
	}
	if root.Kind() != Object || strings.Join(keys, " ") != "a b c/d e~f" {
		t.Error(root.Kind(), keys)
	}
	a, err := root.Get("a")
	if err != nil {
		t.Fatal(err)
	}
	if v, err := a.Index(1); err != nil || v.Interface() != int64(-2) {
		t.Error(v, err)
	}
	if v, err := d.Pointer("/e~0f/1/k/0"); err != nil || v.Interface() != int64(0) {
		t.Error(v, err)
	}
	if v, err := d.Pointer("/b/\u00e9\n"); err != nil {
		t.Error(err)
	} else if s, ok := v.Str(); !ok || s != "xé😀" {
		t.Error(s, ok)
	}
	for want, f := range map[error]func() (Value, error){
		ErrNotFound: func() (Value, error) { return a.Index(7) },
		ErrKind:     func() (Value, error) { return a.Get("x") },
		Error(13):   func() (Value, error) { return d.Pointer("a") },
	} {
		if _, err := f(); err != want {
			t.Errorf("%v, want %v", err, want)
		}
	}
}

func TestMinify(t *testing.T) {
	if out, err := Minify([]byte(` { "a b" : [ 1 , 2 ] } `)); err != nil || string(out) != `{"a b":[1,2]}` {
		t.Error(string(out), err)
	}
	if out, err := Minify(nil); err != nil || len(out) != 0 {
		t.Error(out, err)
	}
	if _, err := Minify([]byte(`"a`)); err != Error(7) {
		t.Error(err)
	}
}
