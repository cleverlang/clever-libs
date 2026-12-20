"""ML-KEM / ML-DSA: round trip, tamper rejection and ACVP keyGen / encapsulation checks."""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import clever_pq  # noqa: E402
from _vectors import load  # noqa: E402


@unittest.skipUnless("ml_kem" in clever_pq.available(), "ML-KEM not compiled into this build")
class MlKemTest(unittest.TestCase):
    def test_roundtrip_and_tamper(self):
        for p in (clever_pq.ML_KEM_768, clever_pq.ML_KEM_1024):
            with self.subTest(p.name):
                ek, dk = p.keygen()
                ct, ss = p.encaps(ek)
                self.assertEqual(p.decaps(dk, ct), ss)
                bad = bytearray(ct)
                bad[0] ^= 1
                self.assertNotEqual(p.decaps(dk, bytes(bad)), ss)  # implicit rejection
                with self.assertRaises(ValueError):
                    p.encaps(b"\xff" * p.encaps_key_size)
                with self.assertRaises(ValueError):
                    p.decaps(dk, ct[:-1])
                self.assertFalse(p.check_decaps_key(dk[:-1]))

    def test_acvp(self):
        for p, tag in ((clever_pq.ML_KEM_768, "768"), (clever_pq.ML_KEM_1024, "1024")):
            vecs = load(f"mlkem{tag}_keygen.vec")
            if vecs is None:
                self.skipTest("tests/vectors not found")
            for v in vecs:
                ek, dk = p.keygen_internal(bytes.fromhex(v["d"]), bytes.fromhex(v["z"]))
                self.assertEqual((ek.hex(), dk.hex()), (v["ek"], v["dk"]))
            for v in load(f"mlkem{tag}_encapdecap.vec"):
                if v.get("function") == "encapsulation":
                    ct, ss = p.encaps_internal(bytes.fromhex(v["ek"]), bytes.fromhex(v["m"]))
                    self.assertEqual((ct.hex(), ss.hex()), (v["c"], v["k"]))


@unittest.skipUnless("ml_dsa" in clever_pq.available(), "ML-DSA not compiled into this build")
class MlDsaTest(unittest.TestCase):
    def test_roundtrip_and_tamper(self):
        for p in (clever_pq.ML_DSA_44, clever_pq.ML_DSA_65, clever_pq.ML_DSA_87):
            with self.subTest(p.name):
                pk, sk = p.keygen()
                sig = p.sign(sk, b"msg", b"ctx")
                self.assertTrue(p.verify(pk, b"msg", sig, b"ctx"))
                self.assertFalse(p.verify(pk, b"msG", sig, b"ctx"))
                self.assertFalse(p.verify(pk, b"msg", sig))
                self.assertFalse(p.verify(pk, b"msg", sig[:-1], b"ctx"))
                d = p.sign(sk, b"", deterministic=True)
                self.assertEqual(d, p.sign(sk, b"", deterministic=True))
                self.assertTrue(p.verify(pk, b"", d))
                self.assertTrue(p.verify_internal(pk, b"raw", p.sign_internal(sk, b"raw")))
                mu = bytes(range(64))
                self.assertTrue(p.verify_mu(pk, mu, p.sign_mu(sk, mu)))
                self.assertFalse(p.verify_mu(pk, mu[:-1], p.sign_mu(sk, mu)))
                with self.assertRaises(ValueError):
                    p.sign(sk, b"m", bytes(256))

    def test_acvp_keygen(self):
        for p, tag in ((clever_pq.ML_DSA_44, "44"), (clever_pq.ML_DSA_65, "65"), (clever_pq.ML_DSA_87, "87")):
            vecs = load(f"mldsa{tag}_keygen.vec")
            if vecs is None:
                self.skipTest("tests/vectors not found")
            for v in vecs:
                pk, sk = p.keygen_internal(bytes.fromhex(v["seed"]))
                self.assertEqual((pk.hex(), sk.hex()), (v["pk"], v["sk"]))


class AvailabilityTest(unittest.TestCase):
    def test_missing_family_is_a_clear_error(self):
        fams = clever_pq.available()
        self.assertTrue(fams <= {"slh_dsa", "ml_kem", "ml_dsa"} and fams)
        if "ml_kem" not in fams:
            with self.assertRaisesRegex(RuntimeError, "not compiled"):
                clever_pq.ML_KEM_768.keygen()
        if "slh_dsa" not in fams:
            with self.assertRaisesRegex(RuntimeError, "not compiled"):
                clever_pq.slh_dsa("sha2_128s")


if __name__ == "__main__":
    unittest.main()
