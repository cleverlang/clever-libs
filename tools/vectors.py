#!/usr/bin/env python3
"""Extracts published test vectors, verbatim, into the one-line format of
tests/vectors/vectors.txt (kind, then hex fields; `-` is the empty string). Sources (none of
them this repository):
  RFCDIR   rfc7748.txt rfc7693.txt rfc8439.txt draft-irtf-cfrg-xchacha-03.txt
  XCRYPTO  golang.org/x/crypto v0.37.0 (BLAKE2s KATs from blake2.net, AEAD, X25519)
  WGGO     golang.zx2c4.com/wireguard (the KDF test)
Run: python3 -I tools/vectors.py RFCDIR XCRYPTO WGGO > tests/vectors/vectors.txt
"""
import os
import re
import sys

rfc, xc, wg = sys.argv[1:4]
out = []


def emit(*f):
    out.append(" ".join(x if x else "-" for x in f))


def read(*p):
    return open(os.path.join(*p)).read()


DUMP = re.compile(r"^\s+\d{3}  ((?:[0-9a-fA-F]{2} ?)+)(?:  .*)?$")


def dump(text, start):
    """the hex dump after the first line holding `start`, skipping page breaks"""
    lines = text[text.index(start) + len(start):].split("\n")[1:]
    h = ""
    for l in lines:
        m = DUMP.match(l)
        if m:
            h += re.sub(r"\s", "", m.group(1)[:48])
        elif not l.strip() or "[Page" in l or re.match(r"^(RFC|Internet-Draft)", l):
            continue
        elif h:
            break
    return h


# --- RFC 7748 section 5.2
t = read(rfc, "rfc7748.txt")
s = t[t.index("5.2.  Test Vectors\n\n   Two"):]
s = s[:s.index("X448:")]
g = re.findall(r"Input scalar:\s+([0-9a-f]{64}).*?Input u-coordinate:\s+([0-9a-f]{64}).*?Output u-coordinate:\s+([0-9a-f]{64})", s, re.S)
assert len(g) == 2
for k, u, o in g:
    emit("x25519", k, u, o)
s = t[t.index("After one iteration:"):]
for n, label in ((1, "After one iteration:"), (1000, "After 1,000 iterations:"), (1000000, "After 1,000,000 iterations:")):
    emit("x25519iter", str(n), re.search(re.escape(label) + r"\s+([0-9a-f]{64})", s).group(1))
s = t[t.index("6.1.  Curve25519\n\n"):]
f = re.findall(r"\s([0-9a-f]{64})\s", s[:s.index("6.2.  Curve448")])
assert len(f) == 5          # a, A, b, B, K
emit("x25519base", f[0], f[1])
emit("x25519base", f[2], f[3])
emit("x25519", f[0], f[3], f[4])
emit("x25519", f[2], f[1], f[4])

# --- RFC 7693: BLAKE2s-256("abc") and appendix E's grand hash
t = read(rfc, "rfc7693.txt")
m = re.search(r"BLAKE2s-256\(\"abc\"\) = ((?:[0-9A-F]{2}\s+)+)", t)
emit("blake2s", "20", "", b"abc".hex(), re.sub(r"\s", "", m.group(1)).lower())
m = re.search(r"blake2s_res\[32\] = \{(.*?)\}", t, re.S)
emit("blake2sgrand", "".join(re.findall(r"0x([0-9A-F]{2})", m.group(1))).lower())

# --- RFC 8439
t = read(rfc, "rfc8439.txt")
s = t[t.index("2.8.2.  Example and Test Vector for AEAD_CHACHA20_POLY1305\n\n"):]
tag = re.search(r"Tag:\s+((?:[0-9a-f]{2}:){15}[0-9a-f]{2})", s).group(1).replace(":", "")
emit("aead", dump(s, "  Key:"), dump(s, "common part:") + dump(s, "  IV:"), dump(s, "AAD:"), dump(s, "Plaintext:"), dump(s, "Ciphertext:") + tag)
s = t[t.index("2.5.2.  Poly1305 Example and Test Vector\n\n"):]
key = re.search(r"Key Material: ([0-9a-f:\s]+?)\n\n", s).group(1)
tag = re.search(r"Tag:\s+((?:[0-9a-f]{2}:){15}[0-9a-f]{2})", s).group(1)
assert len(re.sub(r"[:\s]", "", key)) == 64
emit("poly1305", re.sub(r"[:\s]", "", key), b"Cryptographic Forum Research Group".hex(), re.sub(":", "", tag))
s = t[t.index("A.3.  Poly1305 Message Authentication Code\n\n") if "A.3.  Poly1305 Message Authentication Code\n\n" in t else t.rindex("A.3.  "):]
s = s[:s.rindex("A.4.  Poly1305 Key Generation Using ChaCha20")]
parts = re.split(r"Test Vector #\d+:", s)[1:]
assert len(parts) == 11
for i, p in enumerate(parts):
    if i < 4:
        emit("poly1305", dump(p, "One-time Poly1305 Key:"), dump(p, "Text to MAC:"), dump(p, "Tag:"))
    else:
        def field(name):
            m = re.search(r"^   " + name + r":\n((?:   (?:[0-9A-F]{2} ?)+\n)+)", p, re.M)
            return re.sub(r"\s", "", m.group(1)).lower()
        emit("poly1305", field("R") + field("S"), field("data"), field("tag"))
s = t[t.rindex("A.4.  Poly1305 Key Generation Using ChaCha20"):]
s5 = t[t.rindex("A.5.  ChaCha20-Poly1305 AEAD Decryption"):]
emit("aead", dump(s5, "The ChaCha20 Key"), dump(s5, "The nonce:"), dump(s5, "The AAD:"), dump(s5, "Plaintext::") if "Plaintext::" in s5 else "?", dump(s5, "Ciphertext:") + dump(s5, "Received Tag:"))

# --- draft-irtf-cfrg-xchacha-03
t = read(rfc, "draft-irtf-cfrg-xchacha-03.txt")
s = t[t.index("2.2.1.  Test Vector for the HChaCha20 Block Function\n\n"):]
key = re.sub(r"[^0-9a-f]", "", re.search(r"Key = ([0-9a-f:\s]+)\.", s).group(1))
non = re.sub(r"[^0-9a-f]", "", re.search(r"Nonce = \(([0-9a-f:]+)\)", s).group(1))
res = re.findall(r"^ +((?:[0-9a-f]{8} ?){4})$", s[:s.index("Resultant HChaCha20 subkey")], re.M)[-2:]
emit("hchacha", key, non, re.sub(r"\s", "", "".join(res)))
s = t[t.index("A.1.  Example and Test Vector for AEAD_XCHACHA20_POLY1305\n\n"):]
tag = re.search(r"Tag:\s+((?:[0-9a-f]{2}:){15}[0-9a-f]{2})", s).group(1).replace(":", "")
emit("xaead", dump(s, "   Key:"), dump(s, "   IV:"), dump(s, "AAD:"), dump(s, "Plaintext:"), dump(s, "Ciphertext:") + tag)

# --- x/crypto
t = read(xc, "chacha20poly1305", "chacha20poly1305_vectors_test.go")
for m in re.finditer(r"\{\s*(?://[^\n]*\s*)*((?:\"[0-9a-f]*\",\s*){5})\}", t):
    pt, aad, key, nonce, ct = re.findall(r"\"([0-9a-f]*)\"", m.group(1))
    emit("aead" if len(nonce) == 24 else "xaead", key, nonce, aad, pt, ct)
t = read(xc, "blake2s", "blake2s_test.go")
KEY = bytes(range(32)).hex()
for name, nn in (("hashes", "20"), ("hashes128", "10")):
    m = re.search(r"var " + name + r" = \[\]string\{(.*?)\n\}", t, re.S)
    for i, h in enumerate(re.findall(r"\"([0-9a-f]+)\"", m.group(1))):
        emit("blake2s", nn, KEY, bytes(range(i)).hex(), h)
t = read(xc, "curve25519", "vectors_test.go")
hexes = lambda b: "".join("%02x" % int(x, 16) for x in re.findall(r"0x([0-9a-f]{1,2})", b))
m = re.search(r"lowOrderPoints = \[\]\[\]byte\{(.*?)\n\}", t, re.S)
for row in re.findall(r"\{([^}]*)\}", m.group(1)):
    emit("lowpoint", hexes(row))
for m in re.finditer(r"In:\s*\[32\]byte\{([^}]*)\},\s*Base:\s*\[32\]byte\{([^}]*)\},\s*Expect:\s*\[32\]byte\{([^}]*)\}", t):
    emit("x25519", *(hexes(x) for x in m.groups()))

# --- wireguard-go's KDF test
t = read(wg, "device", "kdf_test.go")
for m in re.finditer(r"key:\s*\"([0-9a-f]*)\",\s*input:\s*\"([0-9a-f]*)\",\s*t0:\s*\"([0-9a-f]*)\",\s*t1:\s*\"([0-9a-f]*)\",\s*t2:\s*\"([0-9a-f]*)\"", t):
    emit("kdf", *m.groups())

print("# made by tools/vectors.py from the published sources it names; do not edit")
print("\n".join(out))
