#!/usr/bin/env python3
"""Chain validation: random delegation chains (1..3 zones below the anchor zone), every
zone with its own keys (Ed25519, P-256 or RSA), DS records in the parent signed by the
parent, the final answer signed by the last zone; then mutations with known results: a
wrong anchor, a broken final signature, a DS set without its signature, an expired chain,
and 70 bogus signatures over the answer (the verification budget must stop them).
Run with deps/venv/bin/python.

    tests/chain_test.py --n 100 --seed 1 [--san]
"""
import os
import random
import struct
import subprocess
import sys

import dns.dnssec
import dns.message
import dns.name
import dns.rdatatype
import dns.rrset
from cryptography.hazmat.primitives.asymmetric import ec, ed25519, rsa

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
V_OK, V_NO_KEY, V_BUDGET, V_EXPIRED, V_NO_PROOF, V_NXDOMAIN, V_WILDCARD = 0, 47, 48, 42, 50, 52, 54
NOW = 1_800_000_000
INC, EXP = NOW - 3600, NOW + 86400
POL = dns.dnssec.allow_all_policy
KEYCACHE = {}


def newkey(r, alg):
    k = (alg, r.randrange(3))
    if k not in KEYCACHE:
        KEYCACHE[k] = (ed25519.Ed25519PrivateKey.generate() if alg == 15 else
                       ec.generate_private_key(ec.SECP256R1()) if alg == 13 else
                       rsa.generate_private_key(public_exponent=65537, key_size=2048))
    return KEYCACHE[k]


def resp(qname, qtype, answer):
    m = dns.message.make_query(qname, qtype)
    m.flags |= 0x8000
    m.answer = answer
    return m.to_wire()


def sign(rs, key, signer, dk, exp=EXP):
    return dns.dnssec.sign(rs, key, signer, dk, inception=INC, expiration=exp, policy=POL)


def build(r, mutation=None):
    depth = r.randint(1, 3)
    names = [dns.name.root]
    for i in range(depth):
        names.append(dns.name.Name((("z%d" % r.randint(0, 99)).encode(),) + names[-1].labels))
    zones = []
    for z in names:
        alg = r.choice([8, 13, 15])
        k = newkey(r, alg)
        dk = dns.dnssec.make_dnskey(k.public_key(), dns.dnssec.Algorithm(alg), flags=257)
        zones.append((z, k, dk))
    exp = NOW - 10 if mutation == "expired" else EXP
    segs = []
    evil = ed25519.Ed25519PrivateKey.generate()
    edk = dns.dnssec.make_dnskey(evil.public_key(), dns.dnssec.Algorithm.ED25519, flags=257)
    leafz = names[-1]
    www = dns.name.Name((b"www",) + leafz.labels)
    for i, (z, k, dk) in enumerate(zones):
        ks = dns.rrset.from_rdata(z, 3600, dk)
        ans = [ks, dns.rrset.from_rdata(z, 3600, sign(ks, k, z, dk, exp))]
        # an attacker's key under another owner in the same answer: never in the trusted set
        if mutation == "inject" and i == len(zones) - 1:
            ans.append(dns.rrset.from_rdata(www, 3600, edk))
        if mutation == "injectds" and i == 0 and len(zones) > 1:
            ans.append(dns.rrset.from_rdata(zones[1][0], 3600, edk))
        segs.append(resp(z, "DNSKEY", ans))
        if i + 1 < len(zones):
            cz, _, cdk = zones[i + 1]
            ds = dns.rrset.from_rdata(cz, 3600, dns.dnssec.make_ds(cz, cdk, "SHA256", policy=POL))
            ans = [ds] if mutation == "nodssig" and i == 0 else [ds, dns.rrset.from_rdata(cz, 3600, sign(ds, k, z, dk))]
            if mutation == "injectds" and i == 0:
                # a forged DS signed by the injected key (owner: the child)
                fake = dns.rrset.from_rdata(cz, 3600, dns.dnssec.make_ds(cz, edk, "SHA256", policy=POL))
                ans = [fake, dns.rrset.from_rdata(cz, 3600, sign(fake, evil, cz, edk))]
            segs.append(resp(cz, "DS", ans))
    leaf, lk, ldk = zones[-1]
    owner = dns.name.Name((b"www",) + leaf.labels)
    a = dns.rrset.from_text(owner, 300, "IN", "A", "192.0.2.%d" % r.randint(1, 254), "198.51.100.7")
    sig = sign(a, lk, leaf, ldk)
    sigset = dns.rrset.from_rdata(owner, 300, sig)
    final = resp(owner, "A", [a, sigset])
    if mutation == "inject":
        a2 = dns.rrset.from_text(www, 300, "IN", "A", "203.0.113.66")
        final = resp(www, "A", [a2, dns.rrset.from_rdata(www, 300, sign(a2, evil, www, edk))])
    if mutation == "wildcard":
        star = dns.name.Name((b"*",) + leaf.labels)
        ws = dns.rrset.from_text(star, 300, "IN", "A", "192.0.2.99")
        wsig = sign(ws, lk, leaf, ldk)
        served = dns.name.Name((b"x", b"y") + leaf.labels)
        wa = dns.rrset.RRset(served, ws.rdclass, ws.rdtype); wa.update(ws); wa.ttl = 300
        final = resp(served, "A", [wa, dns.rrset.from_rdata(served, 300, wsig)])
    if mutation in ("nxdomain", "noproof"):
        q = dns.name.Name((b"nx",) + leaf.labels)
        m = dns.message.make_query(q, "A")
        m.flags |= 0x8000 | 3
        if mutation == "nxdomain":
            # the zone holds the apex and www: apex -> www -> apex covers nx and *.
            n1 = dns.rrset.from_text(leaf, 300, "IN", "NSEC", "%s A NS SOA RRSIG NSEC DNSKEY" % www.to_text())
            n2 = dns.rrset.from_text(www, 300, "IN", "NSEC", "%s A RRSIG NSEC" % leaf.to_text())
            auth = []
            for nn in (n1, n2):
                auth += [nn, dns.rrset.from_rdata(nn.name, 300, sign(nn, lk, leaf, ldk))]
            m.authority = auth
        final = m.to_wire()
    if mutation == "badsig":
        final = final[:-1] + bytes([final[-1] ^ 1])
    if mutation == "keytrap":
        m = dns.message.from_wire(final)
        bogus = dns.rrset.RRset(owner, a.rdclass, dns.rdatatype.RRSIG)
        for j in range(70):
            bogus.add(sig.replace(signature=bytes(len(sig.signature) - 1) + bytes([j])), 300)
        m.answer = [a, bogus]
        final = m.to_wire()
    segs.append(final)
    z0, _, dk0 = zones[0]
    anchor_ds = dns.dnssec.make_ds(z0, dk0, "SHA256", policy=POL)
    if mutation == "anchor":
        anchor_ds = anchor_ds.replace(digest=bytes(32))
    anchors = resp(z0, "DS", [dns.rrset.from_rdata(z0, 3600, anchor_ds)])
    chain = b"".join(struct.pack(">H", len(s)) + s for s in segs)
    return anchors, chain


def main():
    a = sys.argv
    n = int(a[a.index("--n") + 1]) if "--n" in a else 100
    seed = int(a[a.index("--seed") + 1]) if "--seed" in a else 1
    r = random.Random(seed)
    cases = []
    for _ in range(n):
        for mut, want in [(None, V_OK), ("anchor", V_NO_KEY), ("badsig", V_NO_KEY), ("nodssig", V_NO_KEY),
                          ("expired", V_EXPIRED), ("keytrap", V_BUDGET), ("inject", V_NO_KEY),
                          ("injectds", V_NO_KEY), ("wildcard", V_WILDCARD), ("nxdomain", V_NXDOMAIN),
                          ("noproof", V_NO_PROOF)]:
            st = r.getstate()
            an, ch = build(r, mut)
            cases.append((an, ch, want, mut))
    data = b"".join(struct.pack("<I", len(x)) + x for an, ch, _, _ in cases for x in (an, ch, struct.pack("<I", NOW)))
    bad = 0
    bins = ["out/test/chain"] + (["out/test/chain-san"] if "--san" in a else [])
    bins += [["node", "--no-maglev", os.path.join(ROOT, "tests/wasm/drivers.mjs"), "chain", w] for w in (a[a.index("--wasm") + 1].split(",") if "--wasm" in a else [])]
    for b in bins:
        p = subprocess.run([os.path.join(ROOT, b)] if isinstance(b, str) else b, input=data, capture_output=True)
        if p.returncode:
            raise SystemExit("%s exited %d: %s" % (b, p.returncode, p.stderr.decode()[-2000:]))
        got = p.stdout.decode().split("\n")
        for i, (_, _, want, mut) in enumerate(cases):
            if got[i] != str(want):
                bad += 1
                if bad <= 8:
                    print("%s: case %d (%s): got %s, want %d" % (b, i, mut, got[i], want))
        print("%s: %d chains, %d wrong" % (os.path.basename(b if isinstance(b, str) else b[-1]), len(cases), bad))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
