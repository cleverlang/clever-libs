import random
import unittest

import clever_utf8 as u


class Utf8Test(unittest.TestCase):
    def test_valid(self):
        for s in ["", "abc", "aé€😀", "é" * 1000, "\0", "\U0010ffff"]:
            b = s.encode()
            self.assertTrue(u.is_valid(b))
            u.validate(memoryview(b))
            self.assertEqual(u.count(bytearray(b)), len(s))
            self.assertEqual(u.utf16_len(b), len(s.encode("utf-16-le")) // 2)

    def test_invalid(self):
        for b, code, pos in [(b"ab\xff", 1, 2), (b"\xe2\x82", 2, 0), (b"a\x80", 3, 1),
                             (b"\xc0\xaf", 4, 0), (b"\xf4\x90\x80\x80", 5, 0),
                             (b"xyz\xed\xa0\x80", 6, 3)]:
            self.assertFalse(u.is_valid(b))
            for f in (u.validate, u.count, u.utf16_len):
                with self.assertRaises(u.Utf8Error) as e:
                    f(b)
                self.assertEqual((e.exception.code, e.exception.position), (code, pos), b)

    def test_against_python(self):
        rng = random.Random(1)
        for _ in range(5000):
            b = bytearray("".join(rng.choices("aé€😀", k=rng.randrange(80))).encode())
            if b and rng.random() < .7:
                b[rng.randrange(len(b))] = rng.randrange(256)
            try:
                want = len(bytes(b).decode())
            except UnicodeDecodeError as e:
                with self.assertRaises(u.Utf8Error) as got:
                    u.count(b)
                self.assertEqual(got.exception.position, e.start)
            else:
                self.assertEqual(u.count(b), want)

    def test_str_is_refused(self):
        self.assertRaises(TypeError, u.is_valid, "abc")


if __name__ == "__main__":
    unittest.main()
