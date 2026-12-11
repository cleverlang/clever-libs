#!/usr/bin/env python3
"""Writes inputs for the native ASan/UBSan run (tests/run.sh): random bytes (invalid UTF-8,
NULs, CR/LF mixes), random markdown fragments, and deep nesting, into DIR.
    tests/c/asan_corpus.py DIR [COUNT] [SEED]"""
import os, random, sys
d = sys.argv[1]; n = int(sys.argv[2]) if len(sys.argv) > 2 else 400; random.seed(int(sys.argv[3]) if len(sys.argv) > 3 else 1)
os.makedirs(d, exist_ok=True)
frags = [b"# ", b"> ", b"- ", b"1. ", b"* ", b"```", b"~~~", b"    ", b"\t", b"\n", b"\r\n", b"\r", b"[", b"]", b"(", b")", b"![", b"<", b">",
         b"<div>", b"<!--", b"-->", b"&", b"&amp;", b"&#x1F600;", b"&#99999999;", b"\\", b"*", b"_", b"~", b"`", b"|", b"---", b"===",
         b"[a]: /u", b"[a]", b"www.x.com", b"http://a.b/(c)", b"a@b.co", b"\xff", b"\xc3", b"\xe2\x82", b"\xf0\x9f\x98\x80", b"\x00",
         b"| a | b |\n|:-|-:|\n", b"- [x] ", b"<script>", b"foo", b" "]
for i in range(n):
    k = i % 3
    if k == 0: data = bytes(random.randrange(256) for _ in range(random.randrange(1, 3000)))
    elif k == 1: data = b"".join(random.choice(frags) for _ in range(random.randrange(1, 400)))
    else:
        depth = random.randrange(1, 3000); unit = random.choice([b"> ", b"- ", b"* ", b"1. ", b"[", b"*", b"_", b"`", b"<", b"(", b"![", b"  - "])
        data = unit * depth + b"x" + random.choice([b"", b"\n" * depth, b"]" * depth, b")" * depth, b"*" * depth])
    open(os.path.join(d, "%04d.md" % i), "wb").write(data)
