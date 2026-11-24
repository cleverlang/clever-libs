#!/usr/bin/env python3
"""The example responses of RFC 4035 Appendix B (NSEC) and RFC 5155 Appendix B (NSEC3),
read from the RFC text: the NSEC/NSEC3 records of each authority section and the
question, through dns_denial (out/test/denial, and both Wasm modules with --wasm). Their
RRSIGs are algorithms 5 and 7 (RSA/SHA-1), which clever-dns does not implement: this
checks the denial logic only. Run with deps/venv/bin/python.
"""
import os
import re
import struct
import subprocess
import sys

import dns.message
import dns.name
import dns.rdatatype
import dns.rrset

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
V_NO_PROOF, V_INSECURE, V_NXDOMAIN, V_NODATA = 50, 51, 52, 53

# (section title, what docs/DESIGN.md §5.6 says dns_denial answers). The appendix's zone
# sets the Opt-Out flag on every NSEC3 ("NSEC3 1 1 12"): when the record covering the next
# closer name has it, the name may be an unsigned delegation (RFC 5155 §9.2), so the name
# error and the wildcard no-data responses prove only V_INSECURE.
WANT4035 = [("B.2.  Name Error", V_NXDOMAIN),
            ("B.3.  No Data Error", V_NODATA),
            ("B.7.  Wildcard No Data Error", V_NODATA),
            ("B.8.  DS Child Zone No Data Error", V_NODATA)]
WANT = [("B.1.  Name Error", V_INSECURE),
        ("B.2.  No Data Error", V_NODATA),
        ("B.2.1.  No Data Error, Empty Non-Terminal", V_NODATA),
        ("B.3.  Referral to an Opt-Out Unsigned Zone", V_INSECURE),
        ("B.5.  Wildcard No Data Error", V_INSECURE),
        ("B.6.  DS Child Zone No Data Error", V_NODATA)]
# the same responses with the Opt-Out flag cleared on every NSEC3: the name error is proven;
# wildcard no-data is not covered by clever-dns (docs/DESIGN.md §5.6)
NO_OPTOUT = {"B.1.  Name Error": V_NXDOMAIN, "B.5.  Wildcard No Data Error": V_NO_PROOF}


def section(txt, title):
    a = txt.rindex("\n" + title + "\n")
    nxt = re.compile(r"\n(B\.\d+(\.\d+)?\.  |Appendix C)")
    m = nxt.search(txt, a + len(title) + 2)
    body = txt[a:m.start() if m else len(txt)]
    # drop the page footers and headers
    body = re.sub(r"\n\S.*\[Page \d+\]\n", "\n", body)
    body = re.sub(r"\nRFC (5155|4035) .*\n", "\n", body)
    # the sections are indented by different amounts: take off the ";;" lines' indent
    ind = min(len(l) - len(l.lstrip()) for l in body.split("\n") if l.lstrip().startswith(";;"))
    return "\n".join(l[ind:] if l[:ind].strip() == "" else l for l in body.split("\n"))


def parse(body):
    q = re.search(r";; Question\n(\S+)\s+IN\s+(\S+)", body)
    auth = body[body.index(";; Authority"):body.index(";; Additional")]
    recs, cur, depth = [], None, 0
    for ln in auth.split("\n"):
        if ln.startswith(";"):
            continue
        if cur is None:
            m = re.match(r"^(\S+)\s+(?:\d+\s+)?(?:IN\s+)?([A-Z][A-Z0-9]*)\s+(.*)$", ln)
            if not m:
                continue
            cur = [m.group(1), m.group(2), m.group(3)]
            depth = ln.count("(") - ln.count(")")
        else:
            cur[2] += " " + ln.strip()
            depth += ln.count("(") - ln.count(")")
        if depth <= 0:
            recs.append(cur)
            cur = None
    return q.group(1), q.group(2), recs


def main():
    a = sys.argv
    t5155 = open(os.path.join(HERE, "vectors", "rfc", "rfc5155.txt")).read()
    t4035 = open(os.path.join(HERE, "vectors", "rfc", "rfc4035.txt")).read()
    cases = []
    todo = ([(t4035, "RFC 4035 " + t, w, False) for t, w in WANT4035] +
            [(t5155, "RFC 5155 " + t, w, False) for t, w in WANT] +
            [(t5155, "RFC 5155 " + t, w, True) for t, w in NO_OPTOUT.items()])
    for txt, title, want, clear in todo:
        qn, qt, recs = parse(section(txt, title[9:]))
        if clear:
            recs = [(o, t, re.sub(r"^\s*1 1 ", "1 0 ", d)) for o, t, d in recs]
            title += " (Opt-Out cleared)"
        m = dns.message.make_query(qn, qt, want_dnssec=True)
        m.flags |= 0x8000
        auth = []
        for owner, t, data in recs:
            if t not in ("NSEC", "NSEC3"):
                continue          # the SOA and the algorithm-7 RRSIGs play no part in the proof
            auth.append(dns.rrset.from_text(owner, 3600, "IN", t, data.replace("(", " ").replace(")", " ")))
        m.authority = auth
        cases.append((title, dns.name.from_text(qn).canonicalize().to_wire(), dns.rdatatype.from_text(qt), m.to_wire(), want))
    data = b"".join(struct.pack("<I", len(x)) + x for _, q, t, w, _ in cases for x in (w, q, struct.pack("<I", t)))
    bins = [[os.path.join(ROOT, "out/test/denial")]]
    for w in (a[a.index("--wasm") + 1].split(",") if "--wasm" in a else []):
        bins.append(["node", "--no-maglev", os.path.join(HERE, "wasm", "drivers.mjs"), "denial", w])
    bad = 0
    for b in bins:
        p = subprocess.run(b, input=data, capture_output=True)
        if p.returncode:
            raise SystemExit("%s exited %d" % (b[-1], p.returncode))
        got = p.stdout.decode().split("\n")
        for i, (title, _, _, _, want) in enumerate(cases):
            if got[i] != str(want):
                bad += 1
                print("%s: %s: got %s, want %d" % (os.path.basename(b[-1]), title, got[i], want))
        print("%s: %d RFC 4035 / RFC 5155 Appendix B responses, %d wrong" % (os.path.basename(b[-1]), len(cases), bad))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
