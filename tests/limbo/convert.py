#!/usr/bin/env python3
"""x509-limbo (limbo.json) -> the case file the C runners read (tests/c/limbo.c, the
differential drivers). Per case, little-endian:

    u32 len, id | u32 len, chain DER (peer, then intermediates) | u32 len, anchors DER |
    u32 len, host | u64 time (Unix, 0: not given) | u8 purpose (0 server, 1 client) |
    u8 expected (1 SUCCESS, 0 FAILURE) | u8 skip (a reason below, 0: none)

Skip reasons (cases outside docs/DESIGN.md's scope, run but not scored):
    1 CRLs (revocation is out of scope)   2 max_chain_depth other than the default
    3 an RFC 822 peer name                4 no peer name

    python3 -I tests/limbo/convert.py out/suites/x509-limbo/limbo.json out/limbo.bin
"""
import base64, calendar, datetime, json, re, struct, sys

def ders(pems):
    out = b""
    for pem in pems:
        body = re.search(r"-----BEGIN CERTIFICATE-----(.*?)-----END CERTIFICATE-----", pem, re.S).group(1)
        out += base64.b64decode("".join(body.split()))
    return out

def blob(b):
    return struct.pack("<I", len(b)) + b

def main():
    doc = json.load(open(sys.argv[1]))
    out = open(sys.argv[2], "wb")
    n = 0
    for tc in doc["testcases"]:
        chain = ders([tc["peer_certificate"]] + tc["untrusted_intermediates"])
        anchors = ders(tc["trusted_certs"])
        name = tc.get("expected_peer_name")
        host = name["value"].encode() if name and name["kind"] in ("DNS", "IP") else b""
        t = tc.get("validation_time")
        when = calendar.timegm(datetime.datetime.fromisoformat(t).utctimetuple()) if t else 0
        eku = tc.get("extended_key_usage") or []
        purpose = 1 if (tc["validation_kind"] == "CLIENT" or "clientAuth" in eku) else 0
        skip = 0
        if tc.get("crls"):
            skip = 1
        elif tc.get("max_chain_depth") is not None:
            skip = 2
        elif name and name["kind"] == "RFC822":
            skip = 3
        elif not name:
            skip = 4
        out.write(blob(tc["id"].encode()) + blob(chain) + blob(anchors) + blob(host) +
                  struct.pack("<QBBB", when, purpose, tc["expected_result"] == "SUCCESS", skip))
        n += 1
    sys.stderr.write("%d cases\n" % n)

main()
