import random
import shutil
import subprocess
import unittest

import clever_lz4 as z

INPUTS = [b"", b"a", b"hello " * 10000, bytes(1 << 20), random.Random(1).randbytes(200_000)]


class Lz4Test(unittest.TestCase):
    def test_block(self):
        for data in INPUTS:
            for level in (-5, 0, 3, 9, 12, 99):
                c = z.compress_block(data, level)
                self.assertEqual(z.decompress_block(c, len(data)), data)
                self.assertEqual(z.decompress_block(c, len(data) + 9), data)
                if data:
                    self.assertRaises(z.Lz4Error, z.decompress_block, c, len(data) - 1)

    def test_frame(self):
        for data in INPUTS:
            for level in (-5, 0, 3, 9, 12):
                for kw in ({}, {"store_size": False}, {"block_size_id": 7, "checksum": True},
                           {"block_checksum": True, "independent_blocks": True}):
                    self.assertEqual(z.decompress(z.compress(data, level, **kw)), data)
        self.assertEqual(z.decompress(z.compress(b"ab") + z.compress(bytes(300_000))),
                         b"ab" + bytes(300_000))

    @unittest.skipUnless(shutil.which("lz4"), "needs the lz4 command")
    def test_against_liblz4(self):
        def lz4(*args, data):
            return subprocess.run(["lz4", "-c", *args], input=data, capture_output=True,
                                  check=True).stdout
        for data in INPUTS:
            self.assertEqual(lz4("-d", data=z.compress(data, checksum=True)), data)
            self.assertEqual(z.decompress(lz4("-9", data=data)), data)

    def test_max_size(self):
        for store_size in (True, False):
            c = z.compress(bytes(1000), store_size=store_size)
            self.assertEqual(z.decompress(c, 1000), bytes(1000))
            for n in (0, 999):
                with self.assertRaises(z.Lz4Error) as e:
                    z.decompress(c, n)
                self.assertEqual(e.exception.code, 11)

    def test_invalid(self):
        c = z.compress(b"hello " * 100, checksum=True)
        for b in [b"not lz4!", c[:-1], c[:5], c[:-1] + bytes([c[-1] ^ 1])]:
            self.assertRaises(z.Lz4Error, z.decompress, b)
        self.assertRaises(z.Lz4Error, z.decompress_block, b"\xff\xff", 100)
        self.assertRaises(ValueError, z.compress, b"", block_size_id=3)
        self.assertRaises(TypeError, z.compress, "text")


if __name__ == "__main__":
    unittest.main()
