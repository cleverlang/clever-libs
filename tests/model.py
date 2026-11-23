#!/usr/bin/env python3
"""A model of the strict HTTP/1.1 head grammar of docs/DESIGN.md (§2, §3, §6), written byte by
byte with no vectors, no fast paths and no tables: the reference that every head of the
differential fuzzer is replayed against (tests/c/dfuzz.c writes DIR/verdicts.bin: every input
with Clever's verdict). Clever must give the model's verdict, error code and head length on
every input, the rejected ones included, so every input that only Clever rejects is rejected
for the reason the rules give.

    python3 -I tests/model.py DIR/verdicts.bin
"""
import struct
import sys

TCHAR = set(b"!#$%&'*+-.^_`|~0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz")
HOSTCH = set(b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~!$&'()*+,;=%:[]")
OWS = (0x20, 0x09)
CR, LF = 0x0D, 0x0A

E = dict(INCOMPLETE=1, TOO_MANY_HEADERS=4, BAD_METHOD=5, BAD_TARGET=6, BAD_VERSION=7, BARE_LF=8, BARE_CR=9,
         BAD_HEADER_NAME=10, BAD_HEADER_VALUE=11, OBS_FOLD=12, BAD_CONTENT_LENGTH=13,
         CONFLICTING_CONTENT_LENGTH=14, CL_AND_TE=15, BAD_TRANSFER_ENCODING=16, CHUNKED_NOT_FINAL=17,
         TE_IN_HTTP10=18, MISSING_HOST=19, DUPLICATE_HOST=20, BAD_HOST=21, BAD_STATUS=22, BODY_FORBIDDEN=23)
CL_MAX = 922337203685477580 * 10   # values below this (law cl_step_bound)
CAP = 64                           # the fuzzer's field slots


class Fail(Exception):
    def __init__(self, code):
        self.code = code


def need(b, i):
    """the byte at i, or INCOMPLETE"""
    if i >= len(b):
        raise Fail(E["INCOMPLETE"])
    return b[i]


def stop_in_value(c):
    return (c < 0x20 and c != 0x09) or c == 0x7F


def fields(b, p, meaning, st):
    count = 0
    while True:
        c = need(b, p)
        if c == CR:
            if need(b, p + 1) != LF:
                raise Fail(E["BARE_CR"])
            st["count"] = count
            return p + 2
        if c == LF:
            raise Fail(E["BARE_LF"])
        if c in OWS:
            raise Fail(E["OBS_FOLD"])
        ne = p
        while ne < len(b) and b[ne] in TCHAR:
            ne += 1
        if ne >= len(b):
            raise Fail(E["INCOMPLETE"])
        if ne == p or b[ne] != ord(":"):
            raise Fail(E["BAD_HEADER_NAME"])
        v = ne + 1
        while v < len(b) and b[v] in OWS:
            v += 1
        e = v
        while e < len(b) and not stop_in_value(b[e]):
            e += 1
        if e >= len(b):
            raise Fail(E["INCOMPLETE"])
        if b[e] != CR:
            raise Fail(E["BARE_LF"] if b[e] == LF else E["BAD_HEADER_VALUE"])
        if need(b, e + 1) != LF:
            raise Fail(E["BARE_CR"])
        ve = e
        while ve > v and b[ve - 1] in OWS:
            ve -= 1
        if count >= CAP:
            raise Fail(E["TOO_MANY_HEADERS"])
        if meaning:
            meaning_of(bytes(b[p:ne]).lower(), b[v:ve], count, st)
        count += 1
        p = e + 2


def meaning_of(name, val, index, st):
    if name == b"content-length":
        if not val or any(c < 0x30 or c > 0x39 for c in val):
            raise Fail(E["BAD_CONTENT_LENGTH"])
        x = int(val)
        if x >= CL_MAX:
            raise Fail(E["BAD_CONTENT_LENGTH"])
        if st["cl_count"] and st["cl"] != x:
            raise Fail(E["CONFLICTING_CONTENT_LENGTH"])
        st["cl_count"] += 1
        st["cl"] = x
    elif name == b"transfer-encoding":
        st["te_count"] += 1
        # tokens separated by exactly one comma with OWS around it, no empty element
        for x in (e.strip(b" \t") for e in bytes(val).split(b",")):
            if not x or any(c not in TCHAR for c in x):
                raise Fail(E["BAD_TRANSFER_ENCODING"])
            chunked = x.lower() == b"chunked"
            if chunked:
                if st["chunked"]:
                    raise Fail(E["BAD_TRANSFER_ENCODING"])
                st["chunked"] = True
            st["last_chunked"] = chunked
    elif name == b"host":
        if any(c not in HOSTCH for c in val):
            raise Fail(E["BAD_HOST"])
        st["host_count"] += 1


def new_state():
    return dict(cl_count=0, cl=0, te_count=0, chunked=False, last_chunked=False, host_count=0, count=0)


def request(b):
    p = 0
    while p < len(b) and b[p] == CR:
        if need(b, p + 1) != LF:
            raise Fail(E["BARE_CR"])
        p += 2
    c = need(b, p)
    if c == LF:
        raise Fail(E["BARE_LF"])
    me = p
    while me < len(b) and b[me] in TCHAR:
        me += 1
    if me >= len(b):
        raise Fail(E["INCOMPLETE"])
    if me == p or b[me] != 0x20:
        raise Fail(E["BAD_METHOD"])
    t0 = me + 1
    te = t0
    while te < len(b) and 0x21 <= b[te] <= 0x7E:
        te += 1
    if te >= len(b):
        raise Fail(E["INCOMPLETE"])
    if b[te] != 0x20:
        raise Fail(E["BAD_VERSION"] if b[te] in (CR, LF) else E["BAD_TARGET"])
    if te == t0:
        raise Fail(E["BAD_TARGET"])
    v = te + 1
    pattern = b"HTTP/1."
    for k in range(7):
        if need(b, v + k) != pattern[k]:
            raise Fail(E["BAD_VERSION"])
    minor = need(b, v + 7)
    if minor not in (0x30, 0x31):
        raise Fail(E["BAD_VERSION"])
    c8 = need(b, v + 8)
    if c8 != CR:
        raise Fail(E["BARE_LF"] if c8 == LF else E["BAD_VERSION"])
    if need(b, v + 9) != LF:
        raise Fail(E["BARE_CR"])
    method = bytes(b[p:me])
    target = bytes(b[t0:te])
    if not target_ok(method, target):
        raise Fail(E["BAD_TARGET"])
    st = new_state()
    end = fields(b, v + 10, True, st)
    minor = minor - 0x30
    if st["te_count"]:
        if minor == 0:
            raise Fail(E["TE_IN_HTTP10"])
        if st["cl_count"]:
            raise Fail(E["CL_AND_TE"])
        if not st["last_chunked"]:
            raise Fail(E["CHUNKED_NOT_FINAL"])
    if st["host_count"] > 1:
        raise Fail(E["DUPLICATE_HOST"])
    if minor == 1 and st["host_count"] == 0:
        raise Fail(E["MISSING_HOST"])
    return end


def target_ok(method, t):
    if method == b"CONNECT":
        if any(c not in HOSTCH for c in t) or b":" not in t:
            return False
        host, _, port = t.rpartition(b":")
        return bool(host) and bool(port) and all(0x30 <= c <= 0x39 for c in port)
    if t[0] == ord("/"):
        return True
    if t == b"*":
        return method == b"OPTIONS"
    if not chr(t[0]).isascii() or not chr(t[0]).isalpha():
        return False
    for c in t[1:]:
        if c == ord(":"):
            return True
        if not ((chr(c).isascii() and chr(c).isalnum()) or c in b"+-."):
            return False
    return False


def response(b):
    pattern = b"HTTP/1."
    for k in range(7):
        if need(b, k) != pattern[k]:
            raise Fail(E["BAD_STATUS"])
    minor = need(b, 7)
    if minor not in (0x30, 0x31):
        raise Fail(E["BAD_STATUS"])
    if need(b, 8) != 0x20:
        raise Fail(E["BAD_STATUS"])
    # the code: three digits then SP, as far as the bytes go; then the first digit 1 .. 5
    for k in (9, 10, 11, 12):
        if k >= len(b):
            break
        if (k == 12 and b[k] != 0x20) or (k < 12 and not 0x30 <= b[k] <= 0x39):
            raise Fail(E["BAD_STATUS"])
    if len(b) > 9 and not 0x31 <= b[9] <= 0x35:
        raise Fail(E["BAD_STATUS"])
    if len(b) < 13:
        raise Fail(E["INCOMPLETE"])
    status = int(bytes(b[9:12]))
    e = 13
    while e < len(b) and not stop_in_value(b[e]):
        e += 1
    if e >= len(b):
        raise Fail(E["INCOMPLETE"])
    if b[e] != CR:
        raise Fail(E["BARE_LF"] if b[e] == LF else E["BAD_STATUS"])
    if need(b, e + 1) != LF:
        raise Fail(E["BARE_CR"])
    st = new_state()
    end = fields(b, e + 2, True, st)
    te, cl = st["te_count"] > 0, st["cl_count"] > 0
    if te and cl:
        raise Fail(E["CL_AND_TE"])
    if te and minor == 0x30:
        raise Fail(E["TE_IN_HTTP10"])
    if (status < 200 or status == 204) and (te or cl):
        raise Fail(E["BODY_FORBIDDEN"])
    return end


def verdict(b, resp):
    try:
        return 0, (response(b) if resp else request(b))
    except Fail as f:
        return f.code, 0


def main(argv):
    data = open(argv[1], "rb").read()
    p = 0
    n = 0
    bad = 0
    by = {}
    while p + 16 <= len(data):
        resp, code, head, ln = struct.unpack_from("<IIII", data, p)
        b = data[p + 16:p + 16 + ln]
        p += 16 + ln
        n += 1
        mc, mh = verdict(b, resp)
        by[mc] = by.get(mc, 0) + 1
        if (mc, mh if mc == 0 else 0) != (code, head if code == 0 else 0):
            bad += 1
            if bad <= 10:
                print(f"DIFF input {n}: Clever {code}/{head}, model {mc}/{mh}: {b[:120]!r}")
    print(f"model: {n} heads, {bad} differ from Clever; model verdicts: " +
          ", ".join(f"{k}: {v}" for k, v in sorted(by.items())))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main(sys.argv)
