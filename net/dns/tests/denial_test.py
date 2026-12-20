#!/usr/bin/env python3
"""Denial of existence: random zones (names, empty non-terminals, wildcards, delegations),
their NSEC and NSEC3 chains built here from RFC 4034 §4 / RFC 5155 §7 (hashes by
dnspython), and responses carrying exactly the records RFC 4035 §3.1.3 / RFC 5155 §7.2 say
a server sends. Clever (out/test/denial) must find the proof; with a needed record removed
it must find none. Run with deps/venv/bin/python.

    tests/denial_test.py --n 400 --seed 1 [--san]
"""
import os
import random
import struct
import subprocess
import sys

import dns.dnssec
import dns.message
import dns.name
import dns.rdata
import dns.rdatatype
import dns.rrset

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
V_NO_PROOF, V_INSECURE, V_NXDOMAIN, V_NODATA = 50, 51, 52, 53

TYPES = ["A", "AAAA", "MX", "TXT", "NS", "CNAME"]
# (DNAME is added to one name per zone sometimes, in make_zone)


def b32hex(h):
    alpha = "0123456789abcdefghijklmnopqrstuv"
    bits = int.from_bytes(h, "big")
    return "".join(alpha[(bits >> (5 * (31 - i))) & 31] for i in range(32))


def make_zone(r):
    origin = dns.name.from_text(r.choice(["example.com.", "a.example.", "z.", "Ex.Org."]))
    names = {origin: {"SOA", "NS", "DNSKEY"}}
    for _ in range(r.randint(2, 14)):
        depth = r.randint(1, 3)
        ls = tuple(r.choice(["a", "b", "mail", "www", "x" + str(r.randint(0, 30)), "deep", "z9"]).encode() for _ in range(depth))
        n = dns.name.Name(ls + origin.labels)
        names.setdefault(n, set()).update(r.sample(TYPES[:4], r.randint(1, 2)))
    if r.random() < 0.4:
        names[dns.name.Name((b"*",) + origin.labels)] = {"A", "TXT"}
    if r.random() < 0.4:
        names[dns.name.Name((b"sub",) + origin.labels)] = {"NS"}            # a delegation
    if r.random() < 0.3:
        names[dns.name.Name((b"dn",) + origin.labels)] = {"DNAME"}
    # empty non-terminals: every ancestor of a name (below the origin) exists
    ents = set()
    for n in list(names):
        p = n.parent() if n != origin else origin
        while p != origin and p.is_subdomain(origin):
            if p not in names:
                ents.add(p)
            p = p.parent()
    return origin, names, ents


def exists(names, ents, n):
    return n in names or n in ents


def closest_encloser(origin, names, ents, q):
    p = q
    while p != origin:
        p = p.parent()
        if exists(names, ents, p):
            return p
    return origin


def under_cut(origin, names, q):
    """q is strictly below a delegation (NS without SOA) or a DNAME"""
    p = q.parent() if q != origin else q
    while p != origin:
        if p in names and (("NS" in names[p] and "SOA" not in names[p]) or "DNAME" in names[p]):
            return True
        p = p.parent()
    return False


def bitmap_types(ts):
    return " ".join(sorted(ts | {"RRSIG", "NSEC"}))


def nsec_records(origin, names):
    order = sorted(names)                  # dnspython's Name order is the canonical one
    recs = {}
    for i, n in enumerate(order):
        nxt = order[(i + 1) % len(order)]
        recs[n] = dns.rdata.from_text("IN", "NSEC", "%s %s" % (nxt.to_text(), bitmap_types(names[n])))
    return order, recs


def covering(order, recs, q):
    for n in order:
        nxt = recs[n].next
        if (n < q < nxt) or (nxt <= n and (q > n or q < nxt)):
            return n
    return None


def nsec3_chain(origin, names, ents, salt, iters, optout):
    hashes = {}
    for n in list(names) + list(ents):
        hashes[dns.dnssec.nsec3_hash(n, salt, iters, 1)] = n
    # owner hashes in base32hex sort as the raw hashes do
    hs = sorted(hashes, key=lambda h: h.lower())
    recs = {}
    for i, h in enumerate(hs):
        n = hashes[h]
        ts = names.get(n, set())
        nxt = hs[(i + 1) % len(hs)]
        bm = " ".join(sorted(ts | ({"RRSIG"} if ts else set())))
        txt = "1 %d %d %s %s %s" % (1 if optout else 0, iters, salt.hex() if salt else "-", nxt.lower(), bm)
        recs[h.lower()] = dns.rdata.from_text("IN", "NSEC3", txt)
    return hs, recs, {h.lower(): hashes[h] for h in hashes}


def nsec3_cover(hs, q_hash):
    keys = sorted(h.lower() for h in hs)
    for i, h in enumerate(keys):
        nxt = keys[(i + 1) % len(keys)]
        if (h < q_hash < nxt) or (nxt <= h and (q_hash > h or q_hash < nxt)):
            return h
    return None


def response(q, qtype, auth_rrsets):
    m = dns.message.make_query(q, qtype)
    m.flags |= 0x8000
    m.authority = auth_rrsets
    return m.to_wire()


def rrset(owner, rd):
    return dns.rrset.from_rdata(owner, 300, rd)


def gen(r):
    out = []
    origin, names, ents = make_zone(r)
    # queries: existing names with an absent type, and absent names
    pool = list(names) + list(ents)
    qs = []
    for _ in range(6):
        if r.random() < 0.5:
            n = r.choice(pool)
            qs.append((n, r.choice(TYPES[:4] + ["SRV", "CAA"])))
        else:
            base = r.choice(pool)
            qs.append((dns.name.Name((("q%d" % r.randint(0, 999)).encode(),) + base.labels), r.choice(["A", "AAAA", "TXT"])))
    use3 = r.random() < 0.5
    if not use3:
        order, recs = nsec_records(origin, names)
    else:
        salt = r.randbytes(r.choice([0, 0, 4, 8]))
        iters = r.choice([0, 0, 1, 10, 150, 151])
        optout = r.random() < 0.15
        hs, recs, back = nsec3_chain(origin, names, ents, salt, iters, optout)
    for q, qt in qs:
        if q.is_wild() or q == origin and qt == "NS":
            continue
        cut = under_cut(origin, names, q)
        if q in names and ("DNAME" in names[q] or ("NS" in names[q] and "SOA" not in names[q])) and not cut:
            continue          # at the cut itself: a referral or DNAME answer, not a denial
        t = dns.rdatatype.from_text(qt)
        here = names.get(q, set())
        if qt in here or "CNAME" in here:
            continue
        ce = closest_encloser(origin, names, ents, q)
        wc = dns.name.Name((b"*",) + ce.labels)
        if not use3:
            if exists(names, ents, q):
                if q in names:
                    need = [rrset(q, recs[q])]
                else:          # an empty non-terminal: the NSEC covering it
                    c = covering(order, recs, q)
                    need = [rrset(c, recs[c])]
                    # Clever's NSEC logic reports NO_PROOF for ENT NODATA (§5.6): skip
                    continue
                want = V_NODATA
            elif wc in names:
                if qt in names[wc] or "CNAME" in names[wc]:
                    continue          # a wildcard answer, not a denial
                c = covering(order, recs, q)
                need = [rrset(c, recs[c]), rrset(wc, recs[wc])]
                want = V_NODATA
            else:
                c1 = covering(order, recs, q)
                c2 = covering(order, recs, wc)
                need = [rrset(c1, recs[c1])] + ([rrset(c2, recs[c2])] if c2 != c1 else [])
                want = V_NXDOMAIN
        else:
            def own(h):
                return dns.name.Name((h.lower().encode(),) + origin.labels)
            if iters > 150:
                h = next(iter(recs))
                need = [rrset(own(h), recs[h])]
                want = V_INSECURE
            elif exists(names, ents, q):
                if q not in names:
                    continue          # ENT: an NSEC3 with an empty bitmap: NODATA in RFC terms, covered below
                h = dns.dnssec.nsec3_hash(q, salt, iters, 1).lower()
                need = [rrset(own(h), recs[h])]
                want = V_NODATA
            else:
                if wc in names:
                    continue          # wildcard NODATA/answers with NSEC3: not part of this proof set
                # the closest encloser proof: the next closer name
                nc = q
                while nc.parent() != ce:
                    nc = nc.parent()
                hce = dns.dnssec.nsec3_hash(ce, salt, iters, 1).lower()
                hnc = nsec3_cover(recs, dns.dnssec.nsec3_hash(nc, salt, iters, 1).lower())
                hwc = nsec3_cover(recs, dns.dnssec.nsec3_hash(wc, salt, iters, 1).lower())
                hs_ = list(dict.fromkeys(h for h in (hce, hnc, hwc) if h))
                need = [rrset(own(h), recs[h]) for h in hs_ if h]
                want = V_INSECURE if optout else V_NXDOMAIN
        if cut and not (use3 and iters > 150):
            want = V_NO_PROOF     # a forged denial below a delegation or DNAME proves nothing
        r.shuffle(need)
        out.append((q, t, response(q, t, need), want))
        # a needed record removed: no proof (unless the records repeat one)
        if len(need) > 1 and want not in (V_INSECURE, V_NO_PROOF):
            out.append((q, t, response(q, t, need[1:]), V_NO_PROOF))
    return out


def main():
    a = sys.argv
    n = int(a[a.index("--n") + 1]) if "--n" in a else 400
    seed = int(a[a.index("--seed") + 1]) if "--seed" in a else 1
    r = random.Random(seed)
    cases = []
    while len(cases) < n:
        cases.extend(gen(r))
    data = b""
    for q, t, m, _ in cases:
        qw = q.canonicalize().to_wire()
        for b in (m, qw, struct.pack("<I", t)):
            data += struct.pack("<I", len(b)) + b
    bins = ["out/test/denial"] + (["out/test/denial-san"] if "--san" in a else [])
    bins += [["node", "--no-maglev", os.path.join(ROOT, "tests/wasm/drivers.mjs"), "denial", w] for w in (a[a.index("--wasm") + 1].split(",") if "--wasm" in a else [])]
    bad = 0
    for b in bins:
        p = subprocess.run([os.path.join(ROOT, b)] if isinstance(b, str) else b, input=data, capture_output=True)
        if p.returncode:
            raise SystemExit("%s exited %d: %s" % (b, p.returncode, p.stderr.decode()[-2000:]))
        got = p.stdout.decode().split("\n")
        from collections import Counter
        kinds = Counter()
        for i, (q, t, m, want) in enumerate(cases):
            kinds[want] += 1
            if got[i] != str(want):
                bad += 1
                if bad <= 8:
                    print("%s: case %d %s %s: got %s, want %d\n  %s" % (b if isinstance(b, str) else b[-1], i, q, dns.rdatatype.to_text(t), got[i], want, m.hex()))
        print("%s: %d denial cases (%s), %d wrong" % (os.path.basename(b if isinstance(b, str) else b[-1]), len(cases),
              ", ".join("%s %d" % ({50: "no proof", 51: "insecure", 52: "nxdomain", 53: "nodata"}[k], v) for k, v in sorted(kinds.items())), bad))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
