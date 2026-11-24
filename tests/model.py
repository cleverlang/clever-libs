"""The oracle: docs/DESIGN.md §3 and §4 in Python, written from the document, not from
the Clever code. parse(msg) -> (count, header fields, records) or ("err", code, at).

The error *position* is part of the contract: each check names the offset it reports.
"""

E_SHORT, E_LABEL_TYPE, E_POINTER, E_NAME_LONG, E_COMPRESSED = 1, 2, 3, 4, 5
E_TRAILING, E_RDATA, E_OPT, E_TOO_MANY, E_QDCOUNT, E_BITMAP, E_TOO_BIG = 6, 7, 8, 9, 10, 11, 12
E_TYPE = 16

MAX_RR = 512


class Err(Exception):
    def __init__(self, code, at):
        super().__init__(code, at)
        self.code, self.at = code, at


def name_scan(m, at, lim, comp):
    """(end, wire length, labels) of the name at `at`; the in-place part inside m[:lim]."""
    pos = frag = at
    wl = 0
    end = None
    labels = []
    for _ in range(256):
        avail = lim if end is None else len(m)
        if pos >= avail:
            raise Err(E_SHORT, pos)
        b0 = m[pos]
        if b0 == 0:
            return (pos + 1 if end is None else end), wl + 1, labels
        top = b0 & 0xC0
        if top == 0xC0:
            if avail - pos < 2:
                raise Err(E_SHORT, pos)
            t = ((b0 & 0x3F) << 8) | m[pos + 1]
            if t >= frag:
                raise Err(E_POINTER, pos)
            if not comp:
                raise Err(E_COMPRESSED, pos)
            if end is None:
                end = pos + 2
            pos = frag = t
            continue
        if top != 0:
            raise Err(E_LABEL_TYPE, pos)
        if wl + 1 + b0 > 254:
            raise Err(E_NAME_LONG, pos)
        if avail - pos <= b0 + 1:
            raise Err(E_SHORT, pos)
        labels.append(bytes(m[pos + 1:pos + 1 + b0]))
        wl += 1 + b0
        pos += 1 + b0
    raise Err(E_POINTER, pos)


def name_fills(m, p, end, comp):
    e, _, _ = name_scan(m, p, end, comp)
    if e != end:
        raise Err(E_RDATA, p)


def bitmap(m, p, end):
    prev = -1
    while p < end:
        if end - p < 2:
            raise Err(E_BITMAP, p)
        w, l = m[p], m[p + 1]
        if w <= prev or l == 0 or l > 32 or end - p - 2 < l or m[p + 1 + l] == 0:
            raise Err(E_BITMAP, p)
        prev = w
        p += 2 + l


def svc_params(m, p, end):
    prev = -1
    while p < end:
        if end - p < 4:
            raise Err(E_RDATA, p)
        key = (m[p] << 8) | m[p + 1]
        l = (m[p + 2] << 8) | m[p + 3]
        if key <= prev or end - p - 4 < l:
            raise Err(E_RDATA, p)
        v = m[p + 4:p + 4 + l]
        if key == 0:
            if l == 0 or l % 2:
                raise Err(E_RDATA, p)
            ks = [(v[i] << 8) | v[i + 1] for i in range(0, l, 2)]
            if any(k == 0 for k in ks) or any(b <= a for a, b in zip(ks, ks[1:])):
                raise Err(E_RDATA, p)
        elif key == 1:
            if l == 0:
                raise Err(E_RDATA, p)
            q = 0
            while q < l:
                if v[q] == 0 or l - q - 1 < v[q]:
                    raise Err(E_RDATA, p)
                q += 1 + v[q]
        elif key == 2 and l != 0:
            raise Err(E_RDATA, p)
        elif key == 3 and l != 2:
            raise Err(E_RDATA, p)
        elif key == 4 and (l == 0 or l % 4):
            raise Err(E_RDATA, p)
        elif key == 6 and (l == 0 or l % 16):
            raise Err(E_RDATA, p)
        elif key == 65535:
            raise Err(E_RDATA, p)
        prev = key
        p += 4 + l


def rdata(m, t, p, n):
    end = p + n
    if t == 1:
        if n != 4:
            raise Err(E_RDATA, p)
    elif t == 28:
        if n != 16:
            raise Err(E_RDATA, p)
    elif t in (2, 3, 4, 5, 7, 8, 9, 12):
        name_fills(m, p, end, True)
    elif t == 39:
        name_fills(m, p, end, False)
    elif t in (6, 14):
        a, _, _ = name_scan(m, p, end, True)
        b, _, _ = name_scan(m, a, end, True)
        if end - b != (20 if t == 6 else 0):
            raise Err(E_RDATA, p)
    elif t == 15:
        if n < 3:
            raise Err(E_RDATA, p)
        name_fills(m, p + 2, end, True)
    elif t == 16:
        q, k = p, 0
        while q < end:
            if end - q - 1 < m[q]:
                raise Err(E_RDATA, q)
            q += 1 + m[q]
            k += 1
        if k < 1:
            raise Err(E_RDATA, p)
    elif t == 33:
        if n < 7:
            raise Err(E_RDATA, p)
        name_fills(m, p + 6, end, False)
    elif t in (43, 59):
        if n < 5:
            raise Err(E_RDATA, p)
    elif t in (48, 60):
        if n < 4:
            raise Err(E_RDATA, p)
    elif t == 46:
        if n < 19:
            raise Err(E_RDATA, p)
        name_scan(m, p + 18, end, False)
    elif t == 47:
        a, _, _ = name_scan(m, p, end, False)
        bitmap(m, a, end)
    elif t in (50, 51):
        if n < 5:
            raise Err(E_RDATA, p)
        sl = m[p + 4]
        if n - 5 < sl:
            raise Err(E_RDATA, p)
        q = p + 5 + sl
        if t == 51:
            if q != end:
                raise Err(E_RDATA, p)
            return
        if end - q < 1:
            raise Err(E_RDATA, p)
        hl = m[q]
        if hl == 0 or end - q - 1 < hl:
            raise Err(E_RDATA, p)
        bitmap(m, q + 1 + hl, end)
    elif t in (64, 65):
        if n < 3:
            raise Err(E_RDATA, p)
        a, _, _ = name_scan(m, p + 2, end, False)
        svc_params(m, a, end)
    elif t == 257:
        if n < 2:
            raise Err(E_RDATA, p)
        tl = m[p + 1]
        if tl == 0 or n - 2 < tl:
            raise Err(E_RDATA, p)
        if not all(chr(c).isascii() and chr(c).isalnum() for c in m[p + 2:p + 2 + tl]):
            raise Err(E_RDATA, p)
    elif t == 41:
        q = p
        while q < end:
            if end - q < 4:
                raise Err(E_OPT, q)
            l = (m[q + 2] << 8) | m[q + 3]
            if end - q - 4 < l:
                raise Err(E_OPT, q)
            q += 4 + l


def be16(m, p):
    return (m[p] << 8) | m[p + 1]


def parse(m):
    """("ok", count, head, recs) or ("err", code, at). head: dict; recs: list of tuples
    (owner offset, type, class, rdlen, ttl, rdata offset, section, owner wire length)."""
    try:
        return _parse(bytes(m))
    except Err as e:
        return ("err", e.code, e.at & 0xFFFFFF)


def _parse(m):
    if len(m) > 65535:
        raise Err(E_TOO_BIG, 0)
    if len(m) < 12:
        raise Err(E_SHORT, 0)
    flags, qd, an, ns, ar = (be16(m, i) for i in (2, 4, 6, 8, 10))
    head = dict(id=be16(m, 0), flags=flags, qd=qd, an=an, ns=ns, ar=ar,
                opt=0, udp=0, ercode=0, version=0, do=0, qname=0, qwl=0, qtype=0, qclass=0)
    if ((flags >> 11) & 15) == 0 and qd > 1:
        raise Err(E_QDCOUNT, 4)
    total = an + ns + ar
    if total > MAX_RR:
        raise Err(E_TOO_MANY, 6)
    p = 12
    for q in range(qd):
        e, wl, _ = name_scan(m, p, len(m), True)
        if len(m) - e < 4:
            raise Err(E_SHORT, e)
        if q == 0:
            head.update(qname=p, qwl=wl, qtype=be16(m, e), qclass=be16(m, e + 2))
        p = e + 4
    recs = []
    opt = 0
    for i in range(total):
        e, wl, _ = name_scan(m, p, len(m), True)
        if len(m) - e < 10:
            raise Err(E_SHORT, e)
        t, cl = be16(m, e), be16(m, e + 2)
        ttl = int.from_bytes(m[e + 4:e + 8], "big")
        n = be16(m, e + 8)
        rd = e + 10
        if len(m) - rd < n:
            raise Err(E_SHORT, rd)
        sec = 1 if i < an else 2 if i < an + ns else 3
        if t == 0 or 251 <= t <= 255:
            raise Err(E_TYPE, e)
        if t == 41:
            if sec != 3 or opt or wl != 1:
                raise Err(E_OPT, p)
            opt = i + 1
            head.update(opt=opt, udp=cl, ercode=ttl >> 24, version=(ttl >> 16) & 255, do=(ttl >> 15) & 1)
        rdata(m, t, rd, n)
        recs.append((p, t, cl, n, ttl, rd, sec, wl))
        p = rd + n
    if p != len(m):
        raise Err(E_TRAILING, p)
    return ("ok", total, head, recs)


# ---- names, for the canonical order and DNSSEC -----------------------------------------------

def name_at(m, at):
    """the labels of the (possibly compressed) name at `at` in a well-formed message"""
    return name_scan(m, at, len(m), True)[2]


def fold(b):
    return bytes(c + 32 if 65 <= c <= 90 else c for c in b)


def canon_key(labels):
    return [fold(l) for l in reversed(labels)]


def name_cmp(a, b):
    ka, kb = canon_key(a), canon_key(b)
    return (ka > kb) - (ka < kb)


def wire(labels):
    return b"".join(bytes([len(l)]) + l for l in labels) + b"\0"


# ---- the reference comparison's form (tests/refcmp.py) -----------------------------------------

def expand_rdata(m, t, p, n):
    """RDATA with its names uncompressed, case kept"""
    end = p + n
    if t in (2, 3, 4, 5, 7, 8, 9, 12, 39):
        return wire(name_at(m, p))
    if t in (6, 14):
        a, _, la = name_scan(m, p, end, True)
        b, _, lb = name_scan(m, a, end, True)
        return wire(la) + wire(lb) + (m[b:end] if t == 6 else b"")
    if t == 15:
        return m[p:p + 2] + wire(name_at(m, p + 2))
    return bytes(m[p:end])


def ref_form(m):
    """"ok <records>" as tests/c/refs.c prints them, or None when the model rejects"""
    res = parse(m)
    if res[0] != "ok":
        return None
    out = ["ok"]
    for (own, t, cl, n, ttl, rd, sec, wl) in res[3]:
        if t == 41:
            continue
        out.append("%d:%s,%d,%d,%d,%s" % (sec, wire(name_at(m, own)).hex(), t, cl, ttl, expand_rdata(m, t, rd, n).hex()))
    return " ".join(out)
