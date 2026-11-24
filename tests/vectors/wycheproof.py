#!/usr/bin/env python3
"""Wycheproof signature vectors -> one line per case for tests/c/vectors.c:

    SPKI-hex ALG-hex SIG-hex MSG-hex EXPECT FILE:TCID

ALG is the content of the signature AlgorithmIdentifier the file's algorithm has in a
certificate (the encodings of docs/DESIGN.md §6.1); EXPECT is 1 valid, 0 invalid,
2 acceptable (either answer is right). Only files whose parameters are ones X.509 here
names are used: PKCS#1 v1.5 and PSS (MGF1 with the same hash, salt = hash length) with
SHA-256/384/512, ECDSA P-256 and P-384 with SHA-256/384/512 (DER signatures), Ed25519.

    python3 -I tests/vectors/wycheproof.py WYCHEPROOF_DIR > out/wycheproof.txt
"""
import json, os, sys

PKCS1 = {"SHA-256": "06092a864886f70d01010b0500", "SHA-384": "06092a864886f70d01010c0500",
         "SHA-512": "06092a864886f70d01010d0500"}
HV = {"SHA-256": 1, "SHA-384": 2, "SHA-512": 3}
def pss(h):
    v = HV[h]
    return ("06092a864886f70d01010a3034a00f300d0609608648016503040201".replace("040201", "0402%02x" % v)
            + "0500a11c301a06092a864886f70d010108300d060960864801650304020%d0500a2030201%02x" % (v, 16 * (v + 1)))
ECDSA = {"SHA-256": "06082a8648ce3d040302", "SHA-384": "06082a8648ce3d040303", "SHA-512": "06082a8648ce3d040304"}
ED25519 = "06032b6570"

FILES = []
for bits in (2048, 3072, 4096):
    for h in ("256", "384", "512"):
        FILES.append(("rsa_signature_%d_sha%s_test.json" % (bits, h), lambda g, h=h: PKCS1["SHA-" + h]))
for name, h in (("rsa_pss_2048_sha256_mgf1_32_test.json", "SHA-256"), ("rsa_pss_3072_sha256_mgf1_32_test.json", "SHA-256"),
                ("rsa_pss_4096_sha256_mgf1_32_test.json", "SHA-256"), ("rsa_pss_2048_sha384_mgf1_48_test.json", "SHA-384"),
                ("rsa_pss_4096_sha384_mgf1_48_test.json", "SHA-384"), ("rsa_pss_4096_sha512_mgf1_64_test.json", "SHA-512")):
    FILES.append((name, lambda g, h=h: pss(h)))
for curve in ("256", "384"):
    for h in ("256", "384", "512"):
        FILES.append(("ecdsa_secp%sr1_sha%s_test.json" % (curve, h), lambda g, h=h: ECDSA["SHA-" + h]))
FILES.append(("ed25519_test.json", lambda g: ED25519))

def main():
    d = os.path.join(sys.argv[1], "testvectors_v1")
    n = 0
    for name, alg in FILES:
        path = os.path.join(d, name)
        if not os.path.exists(path):
            sys.stderr.write("missing %s\n" % name)
            continue
        doc = json.load(open(path))
        for g in doc["testGroups"]:
            spki = g.get("publicKeyDer") or g["publicKey"].get("der") if isinstance(g.get("publicKey"), dict) else g.get("publicKeyDer")
            if not spki:
                continue
            a = alg(g)
            for t in g["tests"]:
                exp = {"valid": 1, "invalid": 0, "acceptable": 2}[t["result"]]
                print(spki, a, t["sig"] or "-", t["msg"] or "-", exp, "%s:%d" % (name, t["tcId"]))
                n += 1
    sys.stderr.write("%d cases\n" % n)

main()
