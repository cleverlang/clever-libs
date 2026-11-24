#!/usr/bin/env python3
"""The RFCs' own DNSSEC examples, read from the RFC text in tests/vectors/rfc/ (fetched
from rfc-editor.org, not retyped): RFC 8080 §6.1 as corrected by verified erratum 4935 (Ed25519, two keys; the published
examples lack the RRSIG's algorithm and labels fields), RFC 6605 §6.1 / §6.2
(P-256; P-384, which clever-dns does not implement), RFC 5702 §6.1 / §6.2 (RSA/SHA-256
with a 512-bit key, below the 1024-bit floor; RSA/SHA-512). Each RRSIG against its DNSKEY
and each DS against its DNSKEY through out/test/dnssec (and both Wasm modules with
--wasm), with the result docs/DESIGN.md §5 says. Run with deps/venv/bin/python.
"""
import os
import re
import struct
import subprocess
import sys

import dns.message
import dns.rdatatype
import dns.rrset

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
RFC = os.path.join(HERE, "vectors", "rfc")

V_OK, V_UNSUPPORTED, V_BAD_KEY = 0, 32, 34


def records(path, start, end):
    """the zone-format records between two section titles of an RFC text"""
    txt = open(path).read()
    a = txt.index(start)
    b = txt.index(end, a + len(start))
    lines = txt[a:b].split("\n")
    out, cur, depth = [], None, 0
    for ln in lines:
        ln = re.sub(r";.*$", "", ln).rstrip()
        if cur is None:
            m = re.match(r"^\s*([A-Za-z0-9.-]+\.)\s+(\d+)\s+IN\s+([A-Z0-9]+)\s*(.*)$", ln)
            if not m:
                continue
            cur = [m.group(1), m.group(2), m.group(3), m.group(4)]
            depth = cur[3].count("(") - cur[3].count(")")
        else:
            if not ln.strip():
                depth = 0          # a blank line ends a record (RFC 8080's RRSIG leaves a "(" open)
            else:
                cur[3] += " " + ln.strip()
                depth += ln.count("(") - ln.count(")")
        if depth <= 0:
            out.append((cur[0], int(cur[1]), cur[2], cur[3].replace("(", " ").replace(")", " ")))
            cur = None
    return out


def rrset(rec):
    owner, ttl, t, data = rec
    return dns.rrset.from_text(owner, ttl, "IN", t, data)


def msg(qname, qtype, sets):
    m = dns.message.make_query(qname, qtype)
    m.flags |= 0x8000
    m.answer = sets
    return m.to_wire()


EXAMPLES = [
    # (rfc, start title, end title, now, want RRSIG result, want DS result)
    ("rfc8080-errata-4935.txt", "6.1.  Ed25519 Examples", "Private-key-format: v1.2\nAlgorithm: 15 (ED25519)\nPrivateKey: DSSF", 1439000000, V_OK, V_OK),
    ("rfc8080-errata-4935.txt", "PrivateKey: DSSF", "6.2.  Ed448 Examples", 1439000000, V_OK, V_OK),
    ("rfc6605.txt", "6.1.  P-256 Example", "6.2.  P-384 Example", 1282000000, V_OK, V_OK),
    ("rfc6605.txt", "6.2.  P-384 Example", "7.  IANA Considerations", 1282000000, V_UNSUPPORTED, V_OK),
    ("rfc5702.txt", "6.1.  RSA/SHA-256 Key and Signature", "6.2.  RSA/SHA-512 Key and Signature", 1500000000, V_BAD_KEY, None),
    ("rfc5702.txt", "6.2.  RSA/SHA-512 Key and Signature", "7.  IANA Considerations", 1500000000, V_OK, None),
]


def main():
    a = sys.argv
    cases, wants = [], []
    for f, s, e, now, wsig, wds in EXAMPLES:
        recs = records(os.path.join(RFC, f), s, e)
        by = {}
        for r in recs:
            by.setdefault(r[2], []).append(r)
        key = rrset(by["DNSKEY"][0])
        sig = rrset(by["RRSIG"][0])
        covered = dns.rdatatype.to_text(sig[0].type_covered)
        data = rrset(by[covered][0])
        ds = [rrset(by["DS"][0])] if "DS" in by else []
        mw = msg(data.name, covered, [data, sig])
        kw = msg(key.name, "DNSKEY", [key])
        dw = msg(key.name, "DS", ds)
        cases.append((mw, kw, dw, now))
        w = {"1:0": wsig}
        if wds is not None and ds:
            w["0~0"] = wds
        wants.append((f + " " + s.split("\n")[0][:30], w))
    data = b"".join(struct.pack("<I", len(x)) + x for c in cases for x in (c[0], c[1], c[2], struct.pack("<I", c[3])))
    bins = [[os.path.join(ROOT, "out/test/dnssec")]]
    for w in (a[a.index("--wasm") + 1].split(",") if "--wasm" in a else []):
        bins.append(["node", "--no-maglev", os.path.join(HERE, "wasm", "drivers.mjs"), "dnssec", w])
    bad = 0
    for b in bins:
        p = subprocess.run(b, input=data, capture_output=True)
        if p.returncode:
            raise SystemExit("%s: exit %d %s" % (b[-1], p.returncode, p.stderr.decode()[-500:]))
        got = p.stdout.decode().split("\n")
        for i, (name, w) in enumerate(wants):
            g = dict(t.split("=") for t in got[i].split()[1:] if "=" in t)
            for k, v in w.items():
                if g.get(k) != str(v):
                    bad += 1
                    print("%s: %s: %s = %s, want %d (%s)" % (os.path.basename(b[-1]), name, k, g.get(k), v, got[i]))
        print("%s: %d RFC examples, %d wrong" % (os.path.basename(b[-1]), len(wants), bad))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
