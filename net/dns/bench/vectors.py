#!/usr/bin/env python3
"""The benchmark's inputs, written to bench/vectors/ (committed, so every run measures the
same bytes): realistic messages, and signed RRsets with their key responses for each
algorithm. Run with deps/venv/bin/python; regenerating changes the keys and signatures."""
import os
import struct
import sys

import dns.dnssec
import dns.edns
import dns.message
import dns.name
import dns.rrset
from cryptography.hazmat.primitives.asymmetric import ec, ed25519, rsa

D = os.path.join(os.path.dirname(os.path.abspath(__file__)), "vectors")
os.makedirs(D, exist_ok=True)
NOW = 1_800_000_000


def put(name, b):
    open(os.path.join(D, name), "wb").write(b)
    print("%-22s %5d bytes" % (name, len(b)))


# 1. a query with EDNS (what a resolver receives)
q = dns.message.make_query("www.example.com.", "AAAA", use_edns=0, payload=1232, want_dnssec=True)
q.id = 0x1234
put("query.bin", q.to_wire())

# 2. a typical answer: CNAME chain, four A records, NS authority, glue, OPT
r = dns.message.make_response(dns.message.make_query("www.example.com.", "A", use_edns=0, payload=1232))
r.answer = [dns.rrset.from_text("www.example.com.", 300, "IN", "CNAME", "www.cdn.example.net."),
            dns.rrset.from_text("www.cdn.example.net.", 60, "IN", "CNAME", "edge-17.lb.cdn.example.net."),
            dns.rrset.from_text("edge-17.lb.cdn.example.net.", 20, "IN", "A", "192.0.2.1", "192.0.2.2", "192.0.2.3", "192.0.2.4")]
r.authority = [dns.rrset.from_text("cdn.example.net.", 3600, "IN", "NS", "ns1.cdn.example.net.", "ns2.cdn.example.net.", "ns3.cdn.example.net.")]
r.additional = [dns.rrset.from_text("ns1.cdn.example.net.", 3600, "IN", "A", "198.51.100.1"),
                dns.rrset.from_text("ns2.cdn.example.net.", 3600, "IN", "AAAA", "2001:db8::2")]
put("answer.bin", r.to_wire())

# 3. a large signed response: MX + TXT + RRSIGs, NSEC3 authority, about 1.5 KB
k = ed25519.Ed25519PrivateKey.generate()
dk = dns.dnssec.make_dnskey(k.public_key(), dns.dnssec.Algorithm.ED25519, flags=256)
z = dns.name.from_text("example.org.")
sets = [dns.rrset.from_text("example.org.", 3600, "IN", "MX", *["%d mx%d.example.org." % (i, i) for i in range(8)]),
        dns.rrset.from_text("example.org.", 3600, "IN", "TXT", '"v=spf1 include:_spf.example.org -all"', '"google-site-verification=abcdefghijklmnopqrstuvwxyz0123456789"'),
        dns.rrset.from_text("example.org.", 3600, "IN", "NS", "a.iana-servers.net.", "b.iana-servers.net.")]
big = dns.message.make_response(dns.message.make_query("example.org.", "ANY", use_edns=0, payload=4096, want_dnssec=True))
big.answer = []
for s in sets:
    big.answer.append(s)
    big.answer.append(dns.rrset.from_rdata(s.name, s.ttl, dns.dnssec.sign(s, k, z, dk, inception=NOW - 3600, expiration=NOW + 86400)))
h = dns.dnssec.nsec3_hash("nx.example.org.", b"\xab\xcd", 0, 1).lower()
n3 = dns.rrset.from_text(h + ".example.org.", 300, "IN", "NSEC3", "1 0 0 abcd %s A NS SOA MX TXT RRSIG DNSKEY NSEC3PARAM" % ("0" * 31 + "1"))
big.authority = [n3, dns.rrset.from_rdata(n3.name, 300, dns.dnssec.sign(n3, k, z, dk, inception=NOW - 3600, expiration=NOW + 86400))]
put("signed.bin", big.to_wire())

# 4. signatures: an A RRset of two records signed by each algorithm, and its key response
for alg, key in [(8, rsa.generate_private_key(public_exponent=65537, key_size=2048)),
                 (13, ec.generate_private_key(ec.SECP256R1())),
                 (15, ed25519.Ed25519PrivateKey.generate())]:
    dk = dns.dnssec.make_dnskey(key.public_key(), dns.dnssec.Algorithm(alg), flags=257)
    rs = dns.rrset.from_text("www.example.com.", 300, "IN", "A", "192.0.2.10", "192.0.2.11")
    sig = dns.dnssec.sign(rs, key, dns.name.from_text("example.com."), dk, inception=NOW - 3600, expiration=NOW + 86400)
    m = dns.message.make_response(dns.message.make_query("www.example.com.", "A"))
    m.answer = [rs, dns.rrset.from_rdata(rs.name, 300, sig)]
    km = dns.message.make_response(dns.message.make_query("example.com.", "DNSKEY"))
    km.answer = [dns.rrset.from_rdata("example.com.", 3600, dk)]
    put("sig%d.bin" % alg, m.to_wire())
    put("key%d.bin" % alg, km.to_wire())
    put("tag%d.bin" % alg, struct.pack("<H", dns.dnssec.key_id(dk)))
