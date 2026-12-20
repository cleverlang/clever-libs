// Go's crypto/x509 over a case file (tests/limbo/convert.py's format): one line per case,
// "OK" or "ERR <message>", in order. x509.Certificate.Verify with the anchors as Roots, the
// rest of the chain as Intermediates, the case's time, the host (a DNS name or an IP
// address; Go's VerifyHostname takes both), and the server or client purpose.
//
//	go run ./tests/diff/go CASES.bin > go.txt
package main

import (
	"bufio"
	"crypto/x509"
	"encoding/binary"
	"fmt"
	"os"
	"strings"
	"time"
)

func split(b []byte) [][]byte {
	var out [][]byte
	for len(b) > 0 {
		if len(b) < 2 {
			return append(out, b)
		}
		hl, cl := 2, int(b[1])
		switch {
		case b[1] < 0x80:
		case b[1] == 0x81 && len(b) > 2:
			hl, cl = 3, int(b[2])
		case b[1] == 0x82 && len(b) > 3:
			hl, cl = 4, int(b[2])<<8|int(b[3])
		case b[1] == 0x83 && len(b) > 4:
			hl, cl = 5, int(b[2])<<16|int(b[3])<<8|int(b[4])
		default:
			return append(out, b)
		}
		if hl+cl > len(b) {
			return append(out, b)
		}
		out = append(out, b[:hl+cl])
		b = b[hl+cl:]
	}
	return out
}

func main() {
	raw, err := os.ReadFile(os.Args[1])
	if err != nil {
		panic(err)
	}
	w := bufio.NewWriter(os.Stdout)
	defer w.Flush()
	o := 0
	blob := func() []byte {
		n := int(binary.LittleEndian.Uint32(raw[o:]))
		b := raw[o+4 : o+4+n]
		o += 4 + n
		return b
	}
	for o < len(raw) {
		_ = blob()
		chain, anchors, host := blob(), blob(), string(blob())
		t := binary.LittleEndian.Uint64(raw[o:])
		purpose := raw[o+8]
		o += 11
		now := time.Now()
		if t != 0 {
			now = time.Unix(int64(t), 0)
		}
		fmt.Fprintln(w, verify(chain, anchors, host, now, purpose))
	}
}

func verify(chain, anchors []byte, host string, now time.Time, purpose byte) (res string) {
	defer func() {
		if r := recover(); r != nil {
			res = fmt.Sprintf("ERR panic: %v", r)
		}
	}()
	parts := split(chain)
	if len(parts) == 0 {
		return "ERR empty"
	}
	ee, err := x509.ParseCertificate(parts[0])
	if err != nil {
		return "ERR parse: " + oneLine(err)
	}
	inter := x509.NewCertPool()
	for _, p := range parts[1:] {
		if c, err := x509.ParseCertificate(p); err == nil {
			inter.AddCert(c)
		}
	}
	roots := x509.NewCertPool()
	for _, p := range split(anchors) {
		if c, err := x509.ParseCertificate(p); err == nil {
			roots.AddCert(c)
		}
	}
	usage := x509.ExtKeyUsageServerAuth
	if purpose == 1 {
		usage = x509.ExtKeyUsageClientAuth
	}
	_, err = ee.Verify(x509.VerifyOptions{DNSName: host, Roots: roots, Intermediates: inter, CurrentTime: now,
		KeyUsages: []x509.ExtKeyUsage{usage}})
	if err != nil {
		return "ERR " + oneLine(err)
	}
	return "OK"
}

func oneLine(err error) string { return strings.ReplaceAll(err.Error(), "\n", " ") }
