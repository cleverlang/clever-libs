import csv
import io
import random
import unittest

import clever_csv as c


class Bindings(unittest.TestCase):
    def test_reads(self):
        t = c.parse(b'\xef\xbb\xbfid,note\r\n1,"a, ""b"""\r\n2,\r\n')
        self.assertEqual((t.records, t.width, len(t)), (3, 2, 3))
        self.assertEqual(list(t.rows()), [[b"id", b"note"], [b"1", b'a, "b"'], [b"2", b""]])
        self.assertEqual(c.parse(bytearray(b"a;b"), delimiter=b";").get(0, 1), b"b")
        self.assertEqual(c.parse(b"").records, 0)
        for row, col in ((3, 0), (0, 2), (-1, 0), (0, -1)):
            with self.assertRaises(IndexError):
                t.get(row, col)

    def test_options(self):
        t = c.parse(b"a\n\n1,2,3\n\n4,5", flags=c.FLEXIBLE | c.SKIP_BLANK)
        self.assertEqual(list(t), [[b"a"], [b"1", b"2", b"3"], [b"4", b"5"]])
        self.assertEqual(t.width, 0)

    def test_errors(self):
        for f in (c.validate, c.parse):
            with self.assertRaises(c.CsvError) as e:
                f(b'a,b\n1,"2"x\n')
            e = e.exception
            self.assertEqual((e.code, e.offset, e.row, e.column), (5, 9, 1, 1))
            for bad in (b'"', b"", b",,", b"\n", b"\xff"):
                with self.assertRaises(c.CsvError):
                    f(b"a", delimiter=bad)
            with self.assertRaises(TypeError):
                f("text")
        self.assertIsNone(c.validate(b"a,b\n1,2\n"))

    def test_fields(self):
        self.assertEqual(c.unescape(b'"b ""c"""'), b'b "c"')
        self.assertEqual(c.unescape(b""), b"")
        self.assertEqual(c.write_field(b'a "b"'), b'"a ""b"""')
        self.assertEqual(c.write_field(b"a,b", delimiter=b";"), b"a,b")
        self.assertEqual((c.write_field(b""), c.write_field(b"", only=True)), (b"", b'""'))
        self.assertEqual(c.write_field(b"=1", flags=c.FORMULA_PREFIX), b"'=1")
        with self.assertRaises(c.CsvError):
            c.write_field(b"=1", flags=c.FORMULA_REJECT)

    def test_python_csv(self):
        r = random.Random(1)
        for size in [3] * 300 + [400] * 10:
            width = r.randint(2, 5)
            rows = [["".join(r.choices('ab ,"\r\né', k=r.choice((0, 1, 4, 90)))) for _ in range(width)]
                    for _ in range(r.randint(1, size))]
            ours = b"".join(b",".join(c.write_field(f.encode()) for f in row) + b"\r\n" for row in rows)
            theirs = io.StringIO(newline="")
            csv.writer(theirs).writerows(rows)
            for text in (ours, theirs.getvalue().encode()):
                self.assertEqual([[f.decode() for f in row] for row in c.parse(text)], rows)
            self.assertEqual(list(csv.reader(io.StringIO(ours.decode(), newline=""))), rows)


if __name__ == "__main__":
    unittest.main()
