"""SLH-DSA: round trip, tamper rejection and ACVP spot checks for all 12 parameter sets.

Run: python -m unittest discover -s tests   (from bindings/python, after installing)
"""
import concurrent.futures
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import clever_pq  # noqa: E402
from clever_pq import FaultDetectedError, PreHash  # noqa: E402
from _vectors import load  # noqa: E402

HAVE_SLH = "slh_dsa" in clever_pq.available()


def flip(b, i):
    b = bytearray(b)
    b[i] ^= 1
    return bytes(b)


@unittest.skipUnless(HAVE_SLH, "SLH-DSA not compiled into this build")
class SlhDsaTest(unittest.TestCase):
    def test_parameter_sets(self):
        self.assertEqual(len(clever_pq.SLH_DSA_PARAMS), 12)
        self.assertIs(clever_pq.slh_dsa("SLH-DSA-SHAKE-256f"), clever_pq.SLH_DSA_SHAKE_256F)
        self.assertIs(clever_pq.slh_dsa("sha2_128s"), clever_pq.SLH_DSA_SHA2_128S)
        with self.assertRaises(ValueError):
            clever_pq.slh_dsa("sha2_512s")
        for p in clever_pq.SLH_DSA_PARAMS:
            self.assertEqual((p.public_key_size, p.secret_key_size), (2 * p.n, 4 * p.n))
        self.assertEqual(PreHash.parse("SHA2-512/256"), PreHash.SHA2_512_256)
        self.assertEqual(PreHash.SHA2_512_224.acvp_name, "SHA2-512/224")

    def test_roundtrip_and_tamper(self):
        msg, ctx = b"clever-pq python binding", b"ctx"
        for i, p in enumerate(clever_pq.SLH_DSA_PARAMS):
            with self.subTest(p.name):
                pk, sk = p.keygen()
                self.assertEqual(len(pk), p.public_key_size)
                self.assertEqual(sk[2 * p.n:], pk)

                sig = p.sign(sk, msg, ctx)  # hedged, os.urandom
                self.assertEqual(len(sig), p.signature_size)
                self.assertTrue(p.verify(pk, msg, sig, ctx))
                self.assertNotEqual(sig, p.sign(sk, msg, ctx), "hedged signatures differ")

                # Tamper rejection.
                self.assertFalse(p.verify(pk, msg + b"!", sig, ctx))
                self.assertFalse(p.verify(pk, msg, sig, b"ctX"))
                self.assertFalse(p.verify(pk, msg, sig))
                self.assertFalse(p.verify(flip(pk, 0), msg, sig, ctx))
                self.assertFalse(p.verify(flip(pk, len(pk) - 1), msg, sig, ctx))
                for j in (0, p.n, len(sig) // 2, len(sig) - 1):
                    self.assertFalse(p.verify(pk, msg, flip(sig, j), ctx), j)
                self.assertFalse(p.verify(pk, msg, sig[:-1], ctx))
                self.assertFalse(p.verify(pk, msg, sig + b"\0", ctx))
                self.assertFalse(p.verify(pk[:-1], msg, sig, ctx))
                self.assertFalse(p.verify(pk, msg, sig, bytes(256)))

                # Deterministic and explicit randomness.
                d = p.sign(sk, msg, ctx, deterministic=True)
                self.assertEqual(d, p.sign(sk, msg, ctx, deterministic=True))
                r = bytes(range(p.n))
                h = p.sign(sk, msg, ctx, addrnd=r)
                self.assertEqual(h, p.sign(sk, msg, ctx, addrnd=bytearray(r)))
                self.assertNotEqual(h, d)

                # Hardened == plain; refuses an inconsistent key.
                self.assertEqual(p.sign_hardened(sk, msg, ctx, addrnd=r), h)
                with self.assertRaises(FaultDetectedError):
                    p.sign_hardened(flip(sk, len(sk) - 1), msg, ctx, deterministic=True)

                # Internal interface.
                s = p.sign_internal(sk, msg)
                self.assertTrue(p.verify_internal(pk, msg, s))
                self.assertFalse(p.verify(pk, msg, s))

                # HashSLH-DSA (rotate through the 12 hashes; all are covered by ACVP).
                ph = PreHash(i + 1)
                s = p.sign_prehash(sk, msg, ph, ctx)
                self.assertTrue(p.verify_prehash(pk, msg, s, ph, ctx))
                self.assertTrue(p.verify_prehash(pk, msg, s, ph.acvp_name, ctx))
                self.assertFalse(p.verify_prehash(pk, msg, s, PreHash((i + 1) % 12 + 1), ctx))
                self.assertFalse(p.verify(pk, msg, s, ctx))
                self.assertFalse(p.verify_prehash(pk, msg, s, 99, ctx))

                # Empty message/context, maximal context, memoryview inputs.
                e = p.sign(sk, b"", deterministic=True)
                self.assertTrue(p.verify(pk, b"", e))
                big = p.sign(sk, msg, b"\x5a" * 255)
                self.assertTrue(p.verify(memoryview(pk), memoryview(msg), memoryview(big), b"\x5a" * 255))

                # Input validation.
                with self.assertRaises(ValueError):
                    p.sign(sk, msg, bytes(256))
                with self.assertRaises(ValueError):
                    p.sign(sk[:-1], msg)
                with self.assertRaises(ValueError):
                    p.sign(sk, msg, addrnd=bytes(p.n - 1))
                with self.assertRaises(ValueError):
                    p.keygen_internal(bytes(p.n), bytes(p.n), bytes(p.n + 1))
                with self.assertRaises(TypeError):
                    p.sign(sk, "text is not bytes")

    def test_module_level_api(self):
        pk, sk = clever_pq.keygen("SLH-DSA-SHA2-128f")
        sig = clever_pq.sign("sha2_128f", sk, b"m", b"c")
        self.assertTrue(clever_pq.verify("SLH-DSA-SHA2-128F", pk, b"m", sig, b"c"))
        sig = clever_pq.sign_hardened("sha2_128f", sk, b"m")
        self.assertTrue(clever_pq.verify("sha2_128f", pk, b"m", sig))
        sig = clever_pq.sign_prehash("sha2_128f", sk, b"m", "SHAKE-256")
        self.assertTrue(clever_pq.verify_prehash("sha2_128f", pk, b"m", sig, PreHash.SHAKE_256))

    def test_threads(self):
        p = clever_pq.SLH_DSA_SHAKE_128F
        pk, sk = p.keygen()
        with concurrent.futures.ThreadPoolExecutor(4) as ex:
            sigs = list(ex.map(lambda k: p.sign(sk, b"%d" % k), range(8)))
        self.assertTrue(all(p.verify(pk, b"%d" % k, s) for k, s in enumerate(sigs)))


@unittest.skipUnless(HAVE_SLH, "SLH-DSA not compiled into this build")
class SlhDsaAcvpTest(unittest.TestCase):
    """All keyGen and sigVer cases; one sigGen case per test group."""

    def test_acvp(self):
        for p in clever_pq.SLH_DSA_PARAMS:
            keygen = load(f"slhdsa/{p.tag}_keygen.vec")
            if keygen is None:
                self.skipTest("tests/vectors/slhdsa not found (set CLEVER_PQ_VECTORS)")
            with self.subTest(p.name, op="keyGen"):
                for v in keygen:
                    pk, sk = p.keygen_internal(*(bytes.fromhex(v[k]) for k in ("skSeed", "skPrf", "pkSeed")))
                    self.assertEqual((pk.hex(), sk.hex()), (v["pk"], v["sk"]), v["tcId"])
            seen = set()
            for v in load(f"slhdsa/{p.tag}_siggen.vec"):
                if v["tgId"] in seen:
                    continue
                seen.add(v["tgId"])
                with self.subTest(p.name, op="sigGen", tcId=v["tcId"]):
                    sk, msg = bytes.fromhex(v["sk"]), bytes.fromhex(v["message"])
                    kw = ({"deterministic": True} if v["deterministic"] == "1"
                          else {"addrnd": bytes.fromhex(v["addrnd"])})
                    if v["interface"] == "internal":
                        sig = p.sign_internal(sk, msg, **kw)
                    elif v["preHash"] == "pure":
                        sig = p.sign(sk, msg, bytes.fromhex(v["context"]), **kw)
                    else:
                        sig = p.sign_prehash(sk, msg, v["hashAlg"], bytes.fromhex(v["context"]), **kw)
                    self.assertEqual(sig.hex(), v["signature"])
            gated = 0
            for v in load(f"slhdsa/{p.tag}_sigver.vec"):
                with self.subTest(p.name, op="sigVer", tcId=v["tcId"]):
                    pk, msg, sig = (bytes.fromhex(v[k]) for k in ("pk", "message", "signature"))
                    gated += len(sig) != p.signature_size
                    if v["interface"] == "internal":
                        got = p.verify_internal(pk, msg, sig)
                    elif v["preHash"] == "pure":
                        got = p.verify(pk, msg, sig, bytes.fromhex(v["context"]))
                    else:
                        got = p.verify_prehash(pk, msg, sig, v["hashAlg"], bytes.fromhex(v["context"]))
                    self.assertEqual(got, v["testPassed"] == "1", v["reason"])
            self.assertGreater(gated, 0)


if __name__ == "__main__":
    unittest.main()
