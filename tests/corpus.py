#!/usr/bin/env python3
"""The test corpus: synthetic inputs that reach every part of the format, plus a few
public files of the host (the system word list, a system binary, the shared benchmark
texts when present). Deterministic (seeded).

    tests/corpus.py DIR [--quick]
"""
import os
import random
import sys

out = sys.argv[1]
quick = "--quick" in sys.argv
os.makedirs(out, exist_ok=True)
rng = random.Random(7932)

def put(name, data):
    with open(os.path.join(out, name), "wb") as f:
        f.write(data)

words = []
if os.path.exists("/usr/share/dict/words"):
    words = open("/usr/share/dict/words", "rb").read().split(b"\n")
    words = [w for w in words if w]
if not words:
    words = [bytes(rng.choice(b"abcdefghijklmnopqrstuvwxyz") for _ in range(rng.randint(2, 9))) for _ in range(5000)]

put("empty.bin", b"")
for n in [1, 2, 3, 4, 5, 7, 8, 15, 16, 17, 31, 64, 100, 255, 256, 1000]:
    put(f"rand{n}.bin", bytes(rng.getrandbits(8) for _ in range(n)))
    put(f"zero{n}.bin", bytes(n))
put("rand64k.bin", rng.randbytes(65536))
# 4-symbol simple prefix codes with lengths 1,2,3,3 where the lowest symbol is not the
# 1-bit one (an encoder bug: the tree-select bit was taken from the lowest symbol)
for i, s in enumerate([b"bbbbaabbcd", b"dcbddcaddaa", b"ccadbacccc", b"dccbccacac"]):
    put(f"simple4-{i}.bin", s)
put("zeros1m.bin", bytes(1 << 20))
put("ab.bin", b"ab" * 50000)
put("period3to15.bin", b"".join(bytes(rng.getrandbits(8) for _ in range(p)) * (4000 // p) for p in range(3, 16)))
# English-like text: dictionary words with capitals, punctuation and spacing (static dictionary hits)
def text(n):
    parts = []
    size = 0
    while size < n:
        w = rng.choice(words)
        r = rng.random()
        if r < 0.1:
            w = w.capitalize()
        elif r < 0.13:
            w = w.upper()
        sep = rng.choice([b" ", b" ", b" ", b", ", b". ", b"\n", b" the ", b" of ", b" and "])
        parts.append(w + sep)
        size += len(w) + len(sep)
    return b"".join(parts)[:n]
put("text1k.txt", text(1000))
put("text100k.txt", text(100000))
if not quick:
    put("text3m.txt", text(3 << 20))
# UTF-8 text: 2-, 3- and 4-byte characters (context mode UTF8, uppercase transforms)
chars = "aeiou ñéüßøåçÄÖÜ ЖЗИКЛМН αβγδεζ 中文字符测试 日本語のテキスト 😀🎉🚀 ".split(" ")
put("utf8.txt", (" ".join(rng.choice(chars) for _ in range(20000))).encode())
# signed-ish binary: small integers as little-endian I16 (context mode signed)
put("i16.bin", b"".join(int(1000 * (rng.random() - 0.5)).to_bytes(2, "little", signed=True) for _ in range(30000)))
# a long run over 16 MiB needs more than one meta-block
if not quick:
    put("rep17m.bin", (b"brotli " * 3000000)[: 17 << 20])
# structured: JSON-like and HTML-like
put("json.txt", ("[" + ",".join('{"id":%d,"name":"%s","tags":["%s","%s"],"v":%f}' % (i, rng.choice(words).decode(errors="replace"), rng.choice(words).decode(errors="replace"), rng.choice(words).decode(errors="replace"), rng.random()) for i in range(3000)) + "]").encode())
put("html.txt", b"".join(b'<div class="item"><a href="https://example.com/%d">%s</a></div>\n' % (i, rng.choice(words)) for i in range(4000)))
for path, name in [("/usr/share/dict/words", "words.txt"), ("/bin/ls", "ls.bin")]:
    if os.path.exists(path):
        data = open(path, "rb").read()
        put(name, data if not quick else data[:300000])
bench = "/Users/betterclever/projects/clever/bench-clevertools/data"
if not quick:
    for name in ["text-c.txt", "data.json"]:
        p = os.path.join(bench, name)
        if os.path.exists(p):
            os.symlink(p, os.path.join(out, "bench-" + name)) if not os.path.exists(os.path.join(out, "bench-" + name)) else None
