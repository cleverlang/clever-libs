import random
import unittest

import clever_zstd as z

try:
    from compression import zstd as reference  # Python 3.14+
except ImportError:
    reference = None

INPUTS = [b"", b"a", b"hello " * 10000, bytes(1 << 20), random.Random(1).randbytes(200_000)]


class ZstdTest(unittest.TestCase):
    def test_round_trip(self):
        for data in INPUTS:
            for level in (0, 1, 3, 9, 19):
                c = z.compress(data, level, checksum=level == 9)
                self.assertEqual(z.content_size(c), len(data))
                self.assertEqual(z.decompress(c), data)
        self.assertLess(len(z.compress(INPUTS[2])), 100)

    @unittest.skipUnless(reference, "needs compression.zstd")
    def test_against_libzstd(self):
        for data in INPUTS:
            self.assertEqual(reference.decompress(z.compress(data)), data)
            self.assertEqual(z.decompress(reference.compress(data)), data)
        c = reference.ZstdCompressor()  # a frame that does not declare its size
        frame = c.compress(INPUTS[3]) + c.flush()
        self.assertIsNone(z.content_size(frame))
        self.assertEqual(z.decompress(frame), INPUTS[3])

    def test_frames_are_concatenated(self):
        self.assertEqual(z.decompress(z.compress(b"ab") + z.compress(bytes(300_000))),
                         b"ab" + bytes(300_000))

    def test_max_size(self):
        c = z.compress(bytes(1000))
        self.assertEqual(z.decompress(c, 1000), bytes(1000))
        for n in (0, 999):
            with self.assertRaises(z.ZstdError) as e:
                z.decompress(c, n)
            self.assertEqual(e.exception.code, 70)

    def test_invalid(self):
        c = z.compress(b"hello " * 100, checksum=True)
        bad = [b"not zstd", c[:-1], c[:10], c[:-1] + bytes([c[-1] ^ 1])]
        for b in bad:
            self.assertRaises(z.ZstdError, z.decompress, b)
        self.assertRaises(z.ZstdError, z.content_size, b"not zstd")
        self.assertRaises(ValueError, z.compress, b"", 20)
        self.assertRaises(TypeError, z.compress, "text")


if __name__ == "__main__":
    unittest.main()
