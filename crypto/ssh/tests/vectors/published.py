#!/usr/bin/env python3
"""Vectors from published documents, as lines for tests/c/vectors.c (python3 -I, no input)."""
import os, sys
print("# made by tests/vectors/published.py; do not edit")
# RFC 4251 section 5: mpint (value, representation), given as the magnitude and the whole string
for m, e in [("", "00000000"), ("09a378f9b2e332a7", "0000000809a378f9b2e332a7"), ("80", "000000020080"),
             ("0009a378f9b2e332a7", "0000000809a378f9b2e332a7"), ("00", "00000000"), ("7f", "000000017f"),
             ("ff" * 32, "0000002100" + "ff" * 32), ("00" * 31 + "01", "0000000101")]:
    print("mpint", m or "-", e)
for x, e in [(0, "00000000"), (0x9a378f9b2e332a7, "0000000809a378f9b2e332a7"), (0x80, "000000020080"), (2**64 - 1, "0000000900" + "ff" * 8)]:
    print("mpint64", x, e)
# negative examples of section 5 are canonical mpints that are not magnitudes
for e, ok in [("00000002edcc", 1), ("00000005ff21524111", 1), ("0000000100", 0), ("00000002007f", 0), ("00000002ff80", 0), ("0000000200", 0),
              ("000000020080", 1), ("00000002ff7f", 1), ("0000000180", 1), ("0000", 0), ("ffffffff00", 0)]:
    print("mpcheck", e, ok)
# FIPS 180-4 examples
A = b"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"
print("sha256", b"abc".hex(), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad")
print("sha256", A.hex(), "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1")
print("sha256", "-", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855")
print("sha512", b"abc".hex(), "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f")
# RFC 7748
print("x25519 a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4 e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552")
print("x25519 4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493 95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957")
print("x25519 77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f 4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742")
print("x25519base 77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a 8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a")
print("x25519base 5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f")
# low-order X25519 points (RFC 7748 section 6.1): K must be refused
for u in ["00" * 32, "01" + "00" * 31, "e0eb7a7c3b41b8ae1656e3faf19fc46ada098deb9c32b1fd866205165f49b800",
          "5f9c95bca3508c24b1d0b1559c83ef5b04445cc4581c8e86d8224eddd09f1157", "ecffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f",
          "edffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f", "eeffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff7f"]:
    print("lowpoint", u)
# RFC 8032 section 7.1
for t in ["9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60 d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a - e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b",
          "4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb 3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c 72 92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00",
          "c5aa8df43f9f837bedb7442f31dcb7b166d38535076f094b85ce3a2e0b4458f7 fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025 af82 6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a"]:
    print("ed25519", t)
# NIST ACVP ML-KEM-768 (FIPS 203), the copies in clever-pq's tests/vectors
d = os.path.join(os.path.dirname(os.path.abspath(__file__)), "acvp")
for f, kind in [("mlkem768_keygen.vec", "keygen"), ("mlkem768_encapdecap.vec", "encdec")]:
    for st in open(os.path.join(d, f)).read().split("\n\n"):
        kv = dict(l.split("=", 1) for l in st.split("\n") if "=" in l and not l.startswith("#"))
        if kind == "keygen" and "d" in kv:
            print("mlkeygen", kv["d"], kv["z"], kv["ek"], kv["dk"])
        elif kind == "encdec" and kv:
            if "testPassed" in kv:
                if "ek" in kv:
                    print("mlcheck", kv["ek"], 1 if kv["testPassed"].lower() in ("1", "true") else 0)
            elif "m" in kv and "ek" in kv:
                print("mlenc", kv["ek"], kv["m"], kv["c"], kv["k"])
            elif "dk" in kv and "c" in kv and "k" in kv:
                print("mldec", kv["dk"], kv["c"], kv["k"])
