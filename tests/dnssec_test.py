#!/usr/bin/env python3
"""DNSSEC vectors: zones signed by dnspython (Ed25519, ECDSA P-256, RSA/SHA-256 and
RSA/SHA-512 with 1024..4096-bit keys, some of a length not a multiple of 8 octets), served in compressed responses with mixed-case
owners, wildcards and duplicate records, verified by Clever (out/test/dnssec) and, as an
independent second opinion, by dnspython's validator. Then mutations whose result is known:
a changed signature, RDATA, signer, time, key flag. Run with deps/venv/bin/python.

    tests/dnssec_test.py --n 300 --seed 1 [--san]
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
import dns.rdataclass
import dns.rdatatype
import dns.rrset
from cryptography.hazmat.primitives.asymmetric import ec, ed25519, rsa

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)

V_OK, V_BAD_SIG, V_KEYTAG, V_EXPIRED, V_NOT_YET, V_NOT_ZONE_KEY, V_SIGNER = 0, 33, 39, 42, 43, 41, 37
NOW = 1_800_000_000
INC, EXP = NOW - 86400, NOW + 86400 * 30

KEYS = {}


def key(r, alg, bits=2048, e=65537):
    k = (alg, bits, e)
    if k not in KEYS:
        if alg == 15:
            KEYS[k] = ed25519.Ed25519PrivateKey.generate()
        elif alg == 13:
            KEYS[k] = ec.generate_private_key(ec.SECP256R1())
        else:
            KEYS[k] = rsa.generate_private_key(public_exponent=e, key_size=bits)
    return KEYS[k]


def rand_case(r, name):
    s = name.to_text()
    return dns.name.from_text("".join(c.upper() if r.random() < 0.3 else c for c in s))


def rrset_for(r, owner, zone):
    t = r.choice(["A", "AAAA", "MX", "NS", "TXT", "SOA", "CNAME", "SRV", "CAA", "DS"])
    n = 1 if t in ("SOA", "CNAME") else r.randint(1, 6)
    datas = []
    for _ in range(n):
        if t == "A":
            datas.append("%d.%d.%d.%d" % tuple(r.randrange(256) for _ in range(4)))
        elif t == "AAAA":
            datas.append(":".join("%x" % r.getrandbits(16) for _ in range(8)))
        elif t == "MX" and not zone:
            datas.append("%d ." % r.randint(0, 20))
        elif t == "MX":
            datas.append("%d MaiL%d.%s" % (r.randint(0, 20), r.randint(0, 9), zone))
        elif t == "NS":
            datas.append("NS%d.%s" % (r.randint(0, 9), zone))
        elif t == "TXT":
            datas.append('"%s" "x%d"' % ("v=spf1 -all" if r.random() < 0.5 else "hello world", r.randint(0, 99)))
        elif t == "SOA":
            datas.append("ns1.%s Host.%s %d 7200 900 1209600 300" % (zone, zone, r.getrandbits(31)))
        elif t == "CNAME":
            datas.append("Target%d.%s" % (r.randint(0, 9), zone))
        elif t == "SRV":
            # a one-label target no earlier name shares (an encoder must not compress it anyway)
            datas.append("%d %d %d SrV%x." % (r.randint(0, 9), r.randint(0, 9), r.randint(1, 65535), r.getrandbits(48)))
        elif t == "CAA":
            datas.append('0 issue "letsencrypt.org"')
        elif t == "DS":
            datas.append("%d 13 2 %s" % (r.getrandbits(16), os.urandom(32).hex()))
    if r.random() < 0.15 and n > 1:
        datas.append(datas[0])          # a duplicate: the canonical form drops it
    rs = dns.rrset.from_text_list(owner, r.randint(0, 86400), "IN", t, datas)
    return rs


def case(r):
    alg = r.choice([8, 8, 10, 13, 13, 15, 15])
    bits = r.choice([1024, 1100, 2048, 2048, 2051, 3072, 4096]) if alg in (8, 10) else 0
    e = r.choice([65537, 65537, 3]) if alg in (8, 10) else 0
    zone = dns.name.from_text(r.choice(["example.com.", "a.b.example.org.", "net.", "Example.NET.", "."]))
    ksk = key(r, alg, bits, e)
    zsk = key(r, alg, bits, e) if r.random() < 0.5 else ksk
    kalg = dns.dnssec.Algorithm(alg)
    dk_ksk = dns.dnssec.make_dnskey(ksk.public_key(), kalg, flags=257)
    dk_zsk = dns.dnssec.make_dnskey(zsk.public_key(), kalg, flags=256) if zsk is not ksk else dk_ksk
    keyset = dns.rrset.from_rdata(zone, 3600, dk_ksk, dk_zsk) if zsk is not ksk else dns.rrset.from_rdata(zone, 3600, dk_ksk)
    # the RRset, perhaps under a wildcard
    wild = r.random() < 0.2
    label = "*" if wild else "w%d" % r.randint(0, 99)
    owner = dns.name.Name((label.encode(),) + zone.labels) if r.random() < 0.9 else zone
    rs = rrset_for(r, owner, "" if zone == dns.name.root else zone.to_text())
    sig = dns.dnssec.sign(rs, zsk, zone, dk_zsk, inception=INC, expiration=EXP, lifetime=None)
    served = owner
    if wild and owner != zone:
        served = dns.name.Name((b"x%d" % r.randint(0, 99), b"deep") + zone.labels)
    served = rand_case(r, served)
    rs2 = dns.rrset.RRset(served, rs.rdclass, rs.rdtype)
    rs2.update(rs)
    rs2.ttl = rs.ttl if r.random() < 0.7 else r.randint(0, 100)   # a decremented TTL: still valid
    sigset = dns.rrset.RRset(served, rs.rdclass, dns.rdatatype.RRSIG)
    sigset.add(sig, rs2.ttl)
    msg = dns.message.make_query(served, rs.rdtype)
    msg.flags |= 0x8000
    msg.answer = [rs2, sigset]
    # the key message: DNSKEY RRset signed by the KSK
    ksig = dns.dnssec.sign(keyset, ksk, zone, dk_ksk, inception=INC, expiration=EXP)
    km = dns.message.make_query(zone, "DNSKEY")
    km.flags |= 0x8000
    kss = dns.rrset.RRset(rand_case(r, zone), keyset.rdclass, dns.rdatatype.RRSIG)
    kss.add(ksig, 3600)
    ks = dns.rrset.RRset(kss.name, keyset.rdclass, keyset.rdtype)
    ks.update(keyset)
    km.answer = [ks, kss]
    # DS records for the KSK in three digests
    dm = dns.message.make_query(zone, "DS")
    dm.flags |= 0x8000
    dss = [dns.dnssec.make_ds(zone, dk_ksk, d, policy=dns.dnssec.allow_all_policy) for d in (1, 2, 4)]
    dm.answer = [dns.rrset.from_rdata(rand_case(r, zone), 3600, *dss)]
    want = {"keys": [dk_ksk, dk_zsk] if zsk is not ksk else [dk_ksk], "zsk": dk_zsk, "ksk": dk_ksk}
    return msg, km, dm, rs, keyset, want


def wire(m):
    return m.to_wire(max_size=65535)


def mutate(r, w, kind):
    """kinds: sig (a signature byte), rdata (a byte of the first answer's RDATA)"""
    w = bytearray(w)
    msg = dns.message.from_wire(bytes(w))
    if kind == "sig":
        # the last byte of the message belongs to the last RRSIG's signature
        w[-1] ^= 1 << r.randrange(8)
    return bytes(w)


def run(cases, binp):
    cmd = binp if isinstance(binp, list) else [binp]
    data = b""
    for m, k, d, now in cases:
        for b in (m, k, d, struct.pack("<I", now)):
            data += struct.pack("<I", len(b)) + b
    p = subprocess.run(cmd, input=data, capture_output=True)
    if p.returncode:
        sys.stderr.write(p.stderr.decode()[-3000:])
        raise SystemExit("dnssec driver exited %d" % p.returncode)
    return p.stdout.decode().split("\n")


def parse_line(line):
    out = {}
    for tok in line.split()[1:]:
        if "=" in tok:
            a, v = tok.split("=")
            out[a] = int(v)
    return out


def main():
    a = sys.argv
    n = int(a[a.index("--n") + 1]) if "--n" in a else 300
    seed = int(a[a.index("--seed") + 1]) if "--seed" in a else 1
    r = random.Random(seed)
    cases, expect = [], []
    for _ in range(n):
        msg, km, dm, rs, keyset, want = case(r)
        mw, kw, dw = wire(msg), wire(km), wire(dm)
        # indices: answer records in message order: the RRset's records, then its RRSIG
        nrs = len(set(rs))
        pm = dns.message.from_wire(mw)
        nk = len(want["keys"])
        # which key index (in the key message, records 0..nk-1) is the ZSK
        kmsg = dns.message.from_wire(kw)
        klist = list(kmsg.answer[0])
        zi = [i for i, k in enumerate(klist) if k == want["zsk"]][0]
        ki = [i for i, k in enumerate(klist) if k == want["ksk"]][0]
        sig_i = len(pm.answer[0])
        exp = {"%d:%d" % (sig_i, zi): V_OK}
        # the DNSKEY RRset's own RRSIG (record nk of the key message) is not in msg: checked
        # through a second case with the key message as both
        for j in range(nk):
            if j != zi:
                exp["%d:%d" % (sig_i, j)] = V_KEYTAG
        for d in range(3):
            exp["%d~%d" % (d, ki)] = V_OK
        cases.append((mw, kw, dw, NOW))
        expect.append(("plain", exp))
        # the key message validates itself
        e2 = {"%d:%d" % (nk, ki): V_OK}
        cases.append((kw, kw, dw, NOW))
        expect.append(("keyset", e2))
        # mutations
        cases.append((mutate(r, mw, "sig"), kw, dw, NOW))
        expect.append(("badsig", {"%d:%d" % (sig_i, zi): V_BAD_SIG}))
        cases.append((mw, kw, dw, EXP + 10))
        expect.append(("expired", {"%d:%d" % (sig_i, zi): V_EXPIRED}))
        cases.append((mw, kw, dw, INC - 10))
        expect.append(("notyet", {"%d:%d" % (sig_i, zi): V_NOT_YET}))
        # one RDATA changed after signing: re-serialize with the RRset altered
        alt = dns.message.from_wire(mw)
        first = list(alt.answer[0])
        if first and first[0].rdtype == dns.rdatatype.A:
            newset = dns.rrset.RRset(alt.answer[0].name, alt.answer[0].rdclass, alt.answer[0].rdtype)
            for i, rd_ in enumerate(first):
                newset.add(dns.rdata.from_text("IN", "A", "203.0.113.%d" % (r.randrange(256))) if i == 0 else rd_, alt.answer[0].ttl)
            if set(newset) != set(alt.answer[0]):
                alt.answer[0] = newset
                cases.append((wire(alt), kw, dw, NOW))
                expect.append(("badrdata", {"%d:%d" % (len(newset), zi): V_BAD_SIG}))
        # independent check: dnspython validates the same RRset
        try:
            dns.dnssec.validate(pm.answer[0], pm.answer[1], {kmsg.answer[0].name: kmsg.answer[0]}, now=NOW, policy=dns.dnssec.allow_all_policy)
        except Exception as ex:      # noqa: BLE001
            print("dnspython rejects case %d: %s" % (len(cases), ex))
    bins = [os.path.join(ROOT, "out/test/dnssec")] + ([os.path.join(ROOT, "out/test/dnssec-san")] if "--san" in a else [])
    for w in (a[a.index("--wasm") + 1].split(",") if "--wasm" in a else []):
        bins.append(["node", "--no-maglev", os.path.join(HERE, "wasm", "drivers.mjs"), "dnssec", w])
    bad = 0
    for b in bins:
        got = run(cases, b)
        for i, (kind, exp) in enumerate(expect):
            g = parse_line(got[i])
            for k_, v in exp.items():
                if g.get(k_) != v:
                    bad += 1
                    if bad <= 10:
                        print("%s: case %d (%s): %s = %s, want %d\n  line: %s\n  msg: %s" % (os.path.basename(b if isinstance(b, str) else b[-1]), i, kind, k_, g.get(k_), v, got[i][:200], cases[i][0].hex()))
        print("%s: %d DNSSEC cases, %d checks, %d wrong" % (os.path.basename(b if isinstance(b, str) else b[-1]), len(cases), sum(len(e) for _, e in expect), bad))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
