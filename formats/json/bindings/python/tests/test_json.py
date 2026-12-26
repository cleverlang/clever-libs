import json
import unittest

import clever_json as j

TEXT = r'''{"a": [1, -2, 18446744073709551615, 1.5e300, true, false, null],
 "b": {"é\n": "x\u00e9\ud83d\ude00", "": {}}, "c/d": [], "e~f": [[[]], {"k": [0]}], "z": -0.0}'''


class JsonTest(unittest.TestCase):
    def test_validate(self):
        for s in [TEXT, "1", '""', " [ ] ", "[" * 1024 + "]" * 1024]:
            j.validate(s)
            self.assertTrue(j.is_valid(s.encode()))
        for s, code in [("", 8), ("[1,]", 8), ("{} {}", 8), ('"a', 7), ('"\\x"', 5), ("01", 9),
                        ("1e999", 10), ("nul", 11), ("[" * 1025 + "]" * 1025, 12),
                        ('"\\ud800"', 6), (b'"\xff"', 3), ('"\n"', 4)]:
            self.assertFalse(j.is_valid(s), s)
            for f in (j.validate, j.parse, j.loads):
                with self.assertRaises(j.JsonError) as e:
                    f(s)
                self.assertEqual(e.exception.code, code, s)

    def test_loads(self):
        for s in [TEXT, "1", '"x"', "null", "[]", "{}", '{"a":1,"a":[2]}',
                  "[" * 1024 + "]" * 1024]:
            if len(s) < 2000:
                self.assertEqual(repr(j.loads(s)), repr(json.loads(s)))
            self.assertEqual(j.parse(s).to_json().decode(),
                             s if s.startswith('{"a":1') or len(s) > 2000 else
                             json.dumps(json.loads(s), separators=(",", ":"), ensure_ascii=False))

    def test_minify(self):
        self.assertEqual(j.minify(' { "a b" : [ 1 , 2 ] } '), b'{"a b":[1,2]}')
        self.assertEqual(j.minify(b""), b"")
        self.assertRaises(j.JsonError, j.minify, '"a')

    def test_query(self):
        d = j.parse(TEXT)
        root = d.root
        self.assertEqual((root.kind, len(root)), ("object", 5))
        self.assertEqual([k for k, _ in root.items()], ["a", "b", "c/d", "e~f", "z"])
        self.assertEqual(root["a"][2].to_python(), 2**64 - 1)
        self.assertEqual(root["a"][-1].kind, "null")
        self.assertEqual([v.kind for v in root["a"]][3:6], ["number", "boolean", "boolean"])
        self.assertEqual(root["b"]["é\n"].to_python(), "xé😀")
        self.assertEqual(root["b"][""].to_python(), {})
        self.assertEqual(d.pointer("/e~0f/1/k/0").to_python(), 0)
        self.assertEqual(d.pointer("/c~1d").to_python(), [])
        self.assertEqual(d.pointer("").to_python(), root.to_python())
        self.assertIn("a", root)
        self.assertNotIn("nope", root)
        self.assertIsNone(root.get("nope"))
        self.assertRaises(KeyError, lambda: root["nope"])
        self.assertRaises(KeyError, d.pointer, "/a/7")
        self.assertRaises(IndexError, lambda: root["a"][7])
        self.assertRaises(IndexError, lambda: root["a"][-8])
        self.assertRaises(TypeError, lambda: root["a"]["x"])
        self.assertRaises(TypeError, lambda: root[0])
        with self.assertRaises(j.JsonError) as e:
            d.pointer("a")
        self.assertEqual(e.exception.code, 13)


if __name__ == "__main__":
    unittest.main()
