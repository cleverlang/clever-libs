"""Realistic DNS messages for the differential tests and the benchmarks: queries, compressed
responses (CNAME chains, MX, TXT, SOA, SRV, CAA, HTTPS), and DNSSEC-shaped responses
(DNSKEY, DS, RRSIG, NSEC, NSEC3). A small writer with RFC 1035 compression."""
import random
import struct


def labels(s):
    return [l.encode() for l in s.split(".") if l]


class Writer:
    def __init__(self, compress=True):
        self.b = bytearray(12)
        self.tab = {}
        self.compress = compress

    def name(self, ls, comp=True):
        ls = [l if isinstance(l, bytes) else l.encode() for l in ls]
        for i in range(len(ls)):
            key = tuple(x.lower() for x in ls[i:])
            if comp and self.compress and key in self.tab:
                self.b += struct.pack(">H", 0xC000 | self.tab[key])
                return
            if len(self.b) < 0x3FFF:
                self.tab.setdefault(key, len(self.b))
            self.b += bytes([len(ls[i])]) + ls[i]
        self.b += b"\0"

    def rr(self, owner, t, cl, ttl, rdata_fn):
        self.name(owner)
        self.b += struct.pack(">HHI", t, cl, ttl)
        at = len(self.b)
        self.b += b"\0\0"
        rdata_fn(self)
        struct.pack_into(">H", self.b, at, len(self.b) - at - 2)

    def done(self, id_, flags, qd, an, ns, ar):
        struct.pack_into(">HHHHHH", self.b, 0, id_, flags, qd, an, ns, ar)
        return bytes(self.b)


def opt(w, udp=1232, do=1, options=b""):
    w.b += b"\0" + struct.pack(">HHIH", 41, udp, (do << 15), len(options)) + options


def rnd_name(r, base):
    k = r.randint(0, 3)
    return [bytes(r.choice(b"abcdefghijklmnopqrstuvwxyz0123456789-") for _ in range(r.randint(1, 12))) for _ in range(k)] + labels(base)


ZONES = ["example.com", "example.org", "www.example.net", "a.b.c.d.example", "xn--bcher-kva.example", "com", "", "cloudflare-dns.com", "google.com"]


def bitmap(types):
    wins = {}
    for t in types:
        wins.setdefault(t >> 8, set()).add(t & 255)
    out = b""
    for w in sorted(wins):
        bits = bytearray(32)
        for t in wins[w]:
            bits[t >> 3] |= 0x80 >> (t & 7)
        n = max(i for i in range(32) if bits[i]) + 1
        out += bytes([w, n]) + bytes(bits[:n])
    return out


def message(r):
    kind = r.randrange(10)
    zone = r.choice(ZONES)
    q = rnd_name(r, zone)
    w = Writer(compress=r.random() < 0.9)
    qt = r.choice([1, 28, 15, 16, 6, 33, 257, 65, 48, 43, 2, 5])
    w.name(q)
    w.b += struct.pack(">HH", qt, 1)
    if kind == 0:   # a query
        ar = 0
        if r.random() < 0.7:
            opt(w, r.choice([512, 1232, 4096]), r.randint(0, 1), b"" if r.random() < 0.5 else struct.pack(">HH", 10, 8) + r.randbytes(8))
            ar = 1
        return w.done(r.getrandbits(16), 0x0100, 1, 0, 0, ar)
    an = ns = ar = 0
    zl = labels(zone)
    def addr(ws):
        ws.b += r.randbytes(4)
    cur = q
    # a CNAME chain
    for _ in range(r.randint(0, 3) if kind in (1, 2) else 0):
        nxt = rnd_name(r, zone)
        w.rr(cur, 5, 1, r.randint(0, 86400), lambda ws, n=nxt: ws.name(n))
        an += 1
        cur = nxt
    sigs = kind in (5, 6, 7, 8)
    t = qt
    for _ in range(r.randint(1, 8) if kind != 4 else 0):
        if t == 1:
            w.rr(cur, 1, 1, 300, addr)
        elif t == 28:
            w.rr(cur, 28, 1, 300, lambda ws: ws.b.extend(r.randbytes(16)))
        elif t == 15:
            mx = rnd_name(r, zone)
            w.rr(cur, 15, 1, 300, lambda ws, mx=mx: (ws.b.extend(struct.pack(">H", r.randint(0, 50))), ws.name(mx)))
        elif t == 16:
            w.rr(cur, 16, 1, 300, lambda ws: [ws.b.extend(bytes([len(s)]) + s) for s in [r.randbytes(r.randint(0, 60)) for _ in range(r.randint(1, 3))]])
        elif t == 6:
            w.rr(zl, 6, 1, 3600, lambda ws: (ws.name(["ns1"] + zl), ws.name(["hostmaster"] + zl), ws.b.extend(struct.pack(">IIIII", *[r.getrandbits(32) for _ in range(5)]))))
        elif t == 33:
            tg = rnd_name(r, zone)
            w.rr(cur, 33, 1, 300, lambda ws, tg=tg: (ws.b.extend(struct.pack(">HHH", 1, 2, 443)), ws.name(tg, comp=False)))
        elif t == 257:
            w.rr(cur, 257, 1, 300, lambda ws: ws.b.extend(b"\x00\x05issueletsencrypt.org"))
        elif t == 65:
            def https(ws):
                ws.b += struct.pack(">H", 1)
                ws.name([], comp=False)
                ws.b += struct.pack(">HH", 1, 6) + b"\x02h2\x02h3"
                ws.b += struct.pack(">HH", 3, 2) + struct.pack(">H", 8443)
                ws.b += struct.pack(">HH", 4, 8) + r.randbytes(8)
                ws.b += struct.pack(">HH", 6, 16) + r.randbytes(16)
            w.rr(cur, 65, 1, 300, https)
        elif t == 48:
            w.rr(zl, 48, 1, 3600, lambda ws: ws.b.extend(struct.pack(">HBB", r.choice([256, 257]), 3, r.choice([8, 13, 15])) + r.randbytes(r.choice([32, 64, 260]))))
        elif t == 43:
            w.rr(cur, 43, 1, 3600, lambda ws: ws.b.extend(struct.pack(">HBB", r.getrandbits(16), 13, 2) + r.randbytes(32)))
        elif t == 2:
            ns_ = rnd_name(r, zone)
            w.rr(cur, 2, 1, 3600, lambda ws, n=ns_: ws.name(n))
        else:
            w.rr(cur, 5, 1, 300, lambda ws: ws.name(rnd_name(r, zone)))
        an += 1
        if sigs:
            def rrsig(ws, t=t):
                ws.b += struct.pack(">HBBIIIH", t, r.choice([8, 13, 15]), len(cur) - (1 if cur and cur[0] == b"*" else 0), 300, 0x70000000, 0x60000000, r.getrandbits(16))
                ws.name(zl, comp=False)
                ws.b += r.randbytes(64)
            w.rr(cur, 46, 1, 300, rrsig)
            an += 1
    if kind in (3, 4, 6, 7, 8):   # authority: SOA, NSEC/NSEC3, NS
        w.rr(zl, 6, 1, 3600, lambda ws: (ws.name(["ns1"] + zl), ws.name(["hostmaster"] + zl), ws.b.extend(struct.pack(">IIIII", 1, 7200, 900, 1209600, 300))))
        ns += 1
        if kind == 7:
            nx = rnd_name(r, zone)
            w.rr(rnd_name(r, zone), 47, 1, 300, lambda ws, nx=nx: (ws.name(nx, comp=False), ws.b.extend(bitmap(r.sample([1, 2, 6, 15, 16, 28, 46, 47, 48, 257, 65], 4)))))
            ns += 1
        if kind == 8:
            for _ in range(r.randint(1, 3)):
                h = bytes(r.choice(b"0123456789abcdefghijklmnopqrstuv") for _ in range(32))
                w.rr([h] + zl, 50, 1, 300, lambda ws: ws.b.extend(struct.pack(">BBHB", 1, r.randint(0, 1), 0, 4) + r.randbytes(4) + b"\x14" + r.randbytes(20) + bitmap(r.sample([1, 2, 6, 28, 46, 48], 3))))
                ns += 1
        if kind == 6:
            for _ in range(r.randint(1, 4)):
                w.rr(zl, 2, 1, 3600, lambda ws: ws.name(["ns%d" % r.randint(1, 9)] + zl))
                ns += 1
    if kind in (1, 6) :           # additional addresses for the NS names
        for _ in range(r.randint(0, 4)):
            gt = r.choice([1, 28])
            w.rr(["ns%d" % r.randint(1, 9)] + zl, gt, 1, 3600, lambda ws, gt=gt: ws.b.extend(r.randbytes(4 if gt == 1 else 16)))
            ar += 1
    if r.random() < 0.8:
        opt(w, 1232, 1 if sigs else 0)
        ar += 1
    rcode = 3 if kind == 4 else 0
    return w.done(r.getrandbits(16), 0x8180 | rcode | (0x20 if sigs else 0), 1, an, ns, ar)


def corpus(n, seed):
    r = random.Random(seed)
    return [message(r) for _ in range(n)]
