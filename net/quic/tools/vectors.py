#!/usr/bin/env python3
"""tests/vectors/rfc9001.txt: every value of RFC 9001 Appendix A, as `name hex` lines, read
from the RFC's text (out/ref/rfc9001.txt, fetched by tools/fetch_refs.sh).

    python3 -I tools/vectors.py out/ref/rfc9001.txt > tests/vectors/rfc9001.txt
"""
import re
import sys

t = open(sys.argv[1]).read()
t = t[t.rindex("\nA.1.  Keys"):t.rindex("\nAppendix B.")]
t = re.sub(r"\n[^\n]*\[Page \d+\]\n+RFC 9001[^\n]*\n", "\n", t)
secs = {k: s for k, s in re.findall(r"\n(A\.\d)\.  (.*?)(?=\nA\.\d\.  |\Z)", t, re.S)}
HEX = re.compile(r"^[0-9a-f ]+$")


def blocks(s):
    """runs of lines that are only hex, joined"""
    out, cur = [], ""
    for line in s.split("\n"):
        x = line.strip()
        if x and HEX.match(x) and len(x) >= 6:
            cur += x.replace(" ", "")
        elif cur:
            out.append(cur)
            cur = ""
    return out + ([cur] if cur else [])


def val(s, name, start=0):
    m = re.compile(name + r"(?:\s+=\s[^=\n]*\))?\s*=\s*([0-9a-f]+(?:\n\s+[0-9a-f]+\n?)*)").search(s, start)
    return re.sub(r"\s", "", m.group(1)), m.end()


def emit(n, v):
    assert v and len(v) % 2 == 0, n
    print(n, v)


a1 = secs["A.1"]
emit("dcid", "8394c8f03e515708")
assert "0x8394c8f03e515708" in secs["A.4"]
emit("initial_secret", val(a1, "initial_secret")[0])
for who in ("client", "server"):
    v, p = val(a1, rf"\n\s+{who}_initial_secret")
    emit(f"{who}_secret", v)
    for k in ("key", "iv", "hp"):
        v, p = val(a1, rf"\n\s+{k}\s+=\s+HKDF-Expand-Label\({who}_initial_secret[^\n]*\n\s+", p - 1)
        emit(f"{who}_{k}", v)
b = blocks(secs["A.2"])
emit("client_frames", b[0])
emit("client_header", b[1])
emit("client_sample", re.search(r"sample = (\w+)", secs["A.2"]).group(1))
emit("client_mask", re.search(r"mask = [^\n]*\n\s+= (\w+)", secs["A.2"]).group(1))
emit("client_packet", b[-1])
b = blocks(secs["A.3"])
emit("server_frames", b[0])
emit("server_header", b[1])
emit("server_packet", b[-1])
emit("retry_packet", blocks(secs["A.4"])[-1])
a5 = secs["A.5"]
for k in ("secret", "key", "iv", "hp", "ku"):
    v, _ = val(a5, rf"\n\s+{k}\s*(?:=\s+HKDF-Expand-Label[^\n]*)?\n?\s*")
    emit(f"chacha_{k}", v)
emit("chacha_header", re.search(r"unprotected header = (\w+)", a5).group(1))
emit("chacha_nonce", re.search(r"nonce\s+= (\w+)", a5).group(1))
emit("chacha_mask", re.search(r"mask\s+= (\w+)", a5).group(1))
emit("chacha_packet", re.search(r"packet = (\w+)", a5).group(1))
