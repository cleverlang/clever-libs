#!/usr/bin/env python3
"""Differential fuzzing of the reader against Python's zipfile: small archives (stored,
deflate, zip64 fields, data descriptors, comments, directories) are mutated (bytes flipped,
set, 16/32-bit fields overwritten, cut short) and read by both. Whenever Clever accepts an
archive, Python must read the same entries with the same bytes; a Clever-only acceptance is
a failure. (Python-only acceptances are expected: Clever's rules are stricter. They are
counted, by Clever's error code.)

    tests/fuzzdiff.py ZIPCLI WORKDIR SEED N"""
import collections
import io
import os
import random
import subprocess
import sys
import zipfile
import zlib

CLI, WORK, SEED, N = os.path.abspath(sys.argv[1]), sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
os.makedirs(WORK, exist_ok=True)
rnd = random.Random(SEED)


def seeds():
    out = []
    base = {"a.txt": b"hello hello hello world\n" * 20, "d/": b"", "b.bin": bytes(range(256)) * 3, "e": b""}
    for comp in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED):
        for force64 in (False, True):
            for stream in (False, True):
                buf = io.BytesIO()

                class NoSeek(io.RawIOBase):
                    def __init__(s): s.b = bytearray()
                    def writable(s): return True
                    def write(s, x): s.b += x; return len(x)
                target = NoSeek() if stream else buf
                with zipfile.ZipFile(target, "w", compression=comp) as zf:
                    zf.comment = b"c" if force64 else b""
                    for name, data in base.items():
                        zi = zipfile.ZipInfo(name, (2020, 1, 2, 3, 4, 6))
                        zi.compress_type = comp if not name.endswith("/") else zipfile.ZIP_STORED
                        if name.endswith("/"):
                            zf.writestr(zi, b"")
                        else:
                            with zf.open(zi, "w", force_zip64=force64) as w:
                                w.write(data)
                out.append(bytes(target.b if stream else buf.getvalue()))
    return out


def py_read(b):
    try:
        with zipfile.ZipFile(io.BytesIO(b)) as zf:
            return b"".join(b"" if i.is_dir() else zf.read(i) for i in zf.infolist())
    except Exception:
        return None


def mutate(b):
    b = bytearray(b)
    for _ in range(rnd.randint(1, 4)):
        at = rnd.randrange(len(b))
        k = rnd.randrange(5)
        if k == 0:
            b[at] ^= 1 << rnd.randrange(8)
        elif k == 1:
            b[at] = rnd.randrange(256)
        elif k == 2 and at + 2 <= len(b):
            b[at:at + 2] = rnd.choice([b"\xff\xff", b"\x00\x00", rnd.randbytes(2)])
        elif k == 3 and at + 4 <= len(b):
            b[at:at + 4] = rnd.choice([b"\xff\xff\xff\xff", b"\x00\x00\x00\x00", rnd.randbytes(4)])
        else:
            b = b[:at] if rnd.random() < 0.3 and at > 0 else b
    return bytes(b)


def main():
    S = seeds()
    path = os.path.join(WORK, "m.zip")
    acc = rej = pyonly = 0
    codes = collections.Counter()
    for it in range(N):
        b = mutate(rnd.choice(S))
        open(path, "wb").write(b)
        p = subprocess.run([CLI, "cat", path], capture_output=True)
        py = py_read(b)
        if p.returncode == 0:
            acc += 1
            if py is None or py != p.stdout:
                open(os.path.join(WORK, f"diff-{SEED}-{it}.zip"), "wb").write(b)
                print(f"FAIL: Clever accepts an archive Python {'rejects' if py is None else 'reads differently'} (diff-{SEED}-{it}.zip)")
                sys.exit(1)
        else:
            rej += 1
            if py is not None:
                pyonly += 1
                s = p.stderr.decode().strip()
                codes[s.rsplit(" ", 1)[-1]] += 1
    top = ", ".join(f"{c}: {n}" for c, n in codes.most_common(6))
    print(f"   fuzzdiff: {N} mutated archives, {acc} accepted (all read alike by Python), {rej} rejected; "
          f"{pyonly} Python-only reads (Clever's codes {top})")


main()
