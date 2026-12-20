package cleverpq

import (
	"bytes"
	"encoding/hex"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

// vectorDir is <repo>/tests/vectors, overridable with CLEVER_PQ_VECTORS.
func vectorDir() string {
	if d := os.Getenv("CLEVER_PQ_VECTORS"); d != "" {
		return d
	}
	return filepath.Join("..", "..", "tests", "vectors")
}

// loadVectors parses blank-line separated key=value stanzas; it skips the test if missing.
func loadVectors(t *testing.T, rel string) []map[string]string {
	t.Helper()
	data, err := os.ReadFile(filepath.Join(vectorDir(), rel))
	if os.IsNotExist(err) {
		t.Skipf("%s not found (set CLEVER_PQ_VECTORS)", rel)
	} else if err != nil {
		t.Fatal(err)
	}
	var out []map[string]string
	cur := map[string]string{}
	for _, line := range strings.Split(string(data)+"\n", "\n") {
		line = strings.TrimRight(line, "\r")
		if strings.HasPrefix(line, "#") {
			continue
		}
		if strings.TrimSpace(line) == "" {
			if len(cur) > 0 {
				out = append(out, cur)
				cur = map[string]string{}
			}
			continue
		}
		k, v, _ := strings.Cut(line, "=")
		cur[k] = v
	}
	return out
}

func unhex(t *testing.T, v map[string]string, k string) []byte {
	t.Helper()
	b, err := hex.DecodeString(v[k])
	if err != nil {
		t.Fatalf("field %s: %v", k, err)
	}
	return b
}

func flip(b []byte, i int) []byte {
	c := bytes.Clone(b)
	c[i] ^= 1
	return c
}
