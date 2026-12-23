#!/usr/bin/env python3
"""Differential tests of the C build (through tests/c/zipcli.c) against Python's zipfile and
gzip modules and the system's Info-ZIP zip/unzip and gzip, both ways.

    tests/diff.py ZIPCLI WORKDIR DATA_DIR [--quick]

Expected outputs come from the inputs and the other implementations, never from the code
under test. Exit 1 on the first failure."""
import gzip
import hashlib
import io
import os
import random
import shutil
import struct
import subprocess
import sys
import zipfile
import zlib

CLI, WORK, DATA = (os.path.abspath(a) for a in sys.argv[1:4])
QUICK = "--quick" in sys.argv
checks = 0


def fail(msg):
    print("FAIL:", msg)
    sys.exit(1)


def ok():
    global checks
    checks += 1


def run(args, **kw):
    return subprocess.run(args, capture_output=True, **kw)


def cli(*args):
    return run([CLI] + list(args))


def err_code(p):
    # "what: error N"
    s = p.stderr.decode(errors="replace").strip()
    try:
        return int(s.rsplit(" ", 1)[1])
    except Exception:
        return None


def files_set():
    """name -> bytes: text, JSON, a photo, empty, tiny, random, repeated, UTF-8 names, dirs."""
    rnd = random.Random(7)
    f = {}
    f["docs/text-c.txt"] = open(os.path.join(DATA, "text-c.txt"), "rb").read()
    f["data/data.json"] = open(os.path.join(DATA, "data.json"), "rb").read()[: 600000 if QUICK else None]
    f["img/photo.jpg"] = open(os.path.join(DATA, "photo-1080p.jpg"), "rb").read()
    f["empty.bin"] = b""
    f["tiny.txt"] = b"x"
    f["random.bin"] = bytes(rnd.getrandbits(8) for _ in range(70000))
    f["zeros.bin"] = bytes(300000)
    f["ünïcødé/日本語.txt"] = "héllo wörld\n".encode() * 1000
    f["dir/"] = b""
    f["dir/sub/"] = b""
    return f


def write_tree(root, files):
    for name, data in files.items():
        p = os.path.join(root, name)
        if name.endswith("/"):
            os.makedirs(p, exist_ok=True)
        else:
            os.makedirs(os.path.dirname(p) or root, exist_ok=True)
            open(p, "wb").write(data)


def ours_zip(out, level, files, tmp):
    os.makedirs(tmp, exist_ok=True)
    args = []
    for i, (name, data) in enumerate(files.items()):
        if name.endswith("/") or not data:
            args.append(f"{name}=")
        else:
            p = os.path.join(tmp, f"in{i}")
            open(p, "wb").write(data)
            args.append(f"{name}={p}")
    p = cli("zip", out, str(level), *args)
    if p.returncode != 0:
        fail(f"zipcli zip: {p.stderr.decode()}")


def ours_read(path):
    """name -> bytes through zipcli unzip (and list for kinds)."""
    d = path + ".x"
    shutil.rmtree(d, ignore_errors=True)
    p = cli("unzip", path, d)
    if p.returncode != 0:
        return None, err_code(p)
    p = cli("list", path)
    out = {}
    for line in p.stdout.decode().splitlines():
        kind, size, crc, method, name = line.split(" ", 4)
        if kind == "1":
            out[name] = b""
        else:
            out[name] = open(os.path.join(d, name), "rb").read()
    return out, 0


def same(a, b, what):
    if set(a) != set(b):
        fail(f"{what}: names differ: {sorted(set(a) ^ set(b))[:5]}")
    for k in a:
        if a[k] != b[k]:
            fail(f"{what}: {k} differs ({len(a[k])} vs {len(b[k])} bytes)")
    ok()


def main():
    shutil.rmtree(WORK, ignore_errors=True)
    os.makedirs(WORK)
    files = files_set()
    W = lambda n: os.path.join(WORK, n)

    # ------------------------------------------------ ours -> Python, unzip, fflate (wasm test)
    for level in [0, 1, 4, 6, 9]:
        z = W(f"ours{level}.zip")
        ours_zip(z, level, files, W("in"))
        with zipfile.ZipFile(z) as zf:
            if zf.testzip() is not None:
                fail(f"python testzip level {level}")
            got = {i.filename: (b"" if i.is_dir() else zf.read(i)) for i in zf.infolist()}
            for i in zf.infolist():
                if i.filename.endswith("/") != i.is_dir():
                    fail("dir flag")
                if any(ord(c) > 127 for c in i.filename) and not (i.flag_bits & 0x800):
                    fail("utf-8 flag missing")
                if i.date_time != (2024, 5, 17, 13, 45, 30):
                    fail(f"DOS date {i.date_time}")
        same(got, files, f"ours level {level} -> python")
        p = run(["unzip", "-tq", z])
        if p.returncode != 0:
            fail(f"unzip -t level {level}: {p.stdout.decode()} {p.stderr.decode()}")
        ok()
        d = W(f"ux{level}")
        p = run(["unzip", "-q", "-o", z, "-d", d])
        if p.returncode != 0:
            fail(f"unzip level {level}")
        for name, data in files.items():
            if not name.endswith("/") and open(os.path.join(d, name), "rb").read() != data:
                fail(f"unzip content {name}")
        ok()
        # stored only when deflate does not shrink it; never larger than Python's deflate + header
        if level > 0:
            with zipfile.ZipFile(z) as zf:
                for i in zf.infolist():
                    if i.compress_size > i.file_size:
                        fail(f"entry larger than stored: {i.filename}")
            ok()
    print(f"   ours -> python zipfile / unzip: levels 0 1 4 6 9 ({checks} checks)")

    # many entries: the zip64 end record (count >= 65535)
    nmany = 70000
    many = {f"m/{i:05d}.txt": (b"%d\n" % i) for i in range(nmany)}
    z = W("many.zip")
    p = cli("many", z, str(nmany))
    if p.returncode != 0:
        fail("many: " + p.stderr.decode())
    with zipfile.ZipFile(z) as zf:
        if len(zf.infolist()) != nmany or zf.read("m/69999.txt") != b"69999\n":
            fail("many entries via python")
    p = run(["unzip", "-tq", z])
    if p.returncode != 0:
        fail("unzip many")
    p = cli("cat", z)
    if p.returncode != 0 or p.stdout != b"".join(many.values()):
        fail("ours many")
    ok()
    print(f"   {nmany} entries (zip64 end record) -> python / unzip / ours")

    # ------------------------------------------------ Python -> ours
    def py_zip(path, comp, level=None, utf8=True, force64=False, stream=False, comment=b""):
        buf = io.BytesIO()
        target = buf
        if stream:
            class NoSeek(io.RawIOBase):
                def __init__(s): s.b = bytearray()
                def writable(s): return True
                def write(s, x): s.b += x; return len(x)
            target = NoSeek()
        with zipfile.ZipFile(target, "w", compression=comp, compresslevel=level) as zf:
            zf.comment = comment
            for name, data in files.items():
                if name.endswith("/"):
                    zf.writestr(zipfile.ZipInfo(name, (2020, 1, 1, 0, 0, 0)), b"")
                    continue
                zi = zipfile.ZipInfo(name, (2021, 2, 3, 4, 5, 6))
                zi.compress_type = comp
                if level is not None:
                    zi._compresslevel = level
                with zf.open(zi, "w", force_zip64=force64) as w:
                    w.write(data)
        open(path, "wb").write(target.b if stream else buf.getvalue())

    cases = [("stored", zipfile.ZIP_STORED, None, {}), ("deflate1", zipfile.ZIP_DEFLATED, 1, {}),
             ("deflate9", zipfile.ZIP_DEFLATED, 9, {}), ("zip64", zipfile.ZIP_DEFLATED, 6, {"force64": True}),
             ("stream", zipfile.ZIP_DEFLATED, 6, {"stream": True}), ("stream64", zipfile.ZIP_STORED, None, {"stream": True, "force64": True}),
             ("comment", zipfile.ZIP_DEFLATED, 6, {"comment": b"an archive comment"})]
    for tag, comp, level, kw in cases:
        z = W(f"py-{tag}.zip")
        py_zip(z, comp, level, **kw)
        got, e = ours_read(z)
        if got is None:
            fail(f"python {tag} -> ours: error {e}")
        same(got, files, f"python {tag} -> ours")
    print("   python zipfile -> ours: stored, deflate 1/9, zip64 extra fields, data descriptors (streamed), comment")

    # ------------------------------------------------ Info-ZIP zip -> ours
    src = W("tree")
    write_tree(src, files)
    for tag, opts in [("z0", ["-0"]), ("z1", ["-1"]), ("z6", ["-6"]), ("z9", ["-9"]), ("fz", ["-6", "-fz"]),
                      ("fd", ["-6", "-fd"]), ("X", ["-X", "-6"])]:
        z = W(f"infozip-{tag}.zip")
        p = run(["zip", "-q", "-r"] + opts + [z, "."], cwd=src)
        if p.returncode != 0:
            fail(f"zip {tag}: {p.stderr.decode()}")
        got, e = ours_read(z)
        if got is None:
            fail(f"Info-ZIP {tag} -> ours: error {e}")
        got = {k: v for k, v in got.items() if not (k.endswith("/") and k not in files)}
        same(got, files, f"Info-ZIP {tag} -> ours")
    # zip to a pipe: data descriptors, streamed zip64
    z = W("infozip-pipe.zip")
    names = [n for n in files if not n.endswith("/")]
    with open(z, "wb") as out:
        p = subprocess.run(["zip", "-q", "-", *names], cwd=src, stdout=out, stderr=subprocess.PIPE)
    if p.returncode != 0:
        fail("zip -: " + p.stderr.decode())
    got, e = ours_read(z)
    if got is None:
        fail(f"Info-ZIP pipe -> ours: error {e}")
    same(got, {n: files[n] for n in names}, "Info-ZIP pipe -> ours")
    print("   Info-ZIP zip -> ours: -0 -1 -6 -9, -fz (zip64), -fd (descriptors), -X, to a pipe")

    # ------------------------------------------------ rejections
    def py_one(path, name, data=b"abc", comp=zipfile.ZIP_DEFLATED):
        with zipfile.ZipFile(path, "w", compression=comp) as zf:
            zi = zipfile.ZipInfo(name, (2020, 1, 1, 0, 0, 0))
            zi.compress_type = comp
            zf.writestr(zi, data)

    def expect_reject(path, code, what):
        p = cli("cat", path)
        if p.returncode == 0:
            fail(f"{what}: accepted")
        if code is not None and err_code(p) != code:
            fail(f"{what}: error {err_code(p)}, wanted {code}")
        ok()

    for bad in ["../evil.txt", "a/../../evil", "/etc/passwd", "C:/x", "c:x", "a\\b", "..", "a/..", "a/../b/.."]:
        py_one(W("bad.zip"), bad)
        expect_reject(W("bad.zip"), 48, f"path {bad!r}")
    for good in ["...", "a/.../b", "..a", "a..", "./a", "a/./b"]:
        py_one(W("good.zip"), good)
        got, e = ours_read(W("good.zip"))
        if got is None:
            fail(f"name {good!r} rejected: {e}")
        ok()
    p = run(["zip", "-q", "-P", "secret", W("enc.zip"), "tiny.txt"], cwd=src)
    expect_reject(W("enc.zip"), 45, "encrypted")
    py_one(W("bz.zip"), "a.txt", comp=zipfile.ZIP_BZIP2)
    expect_reject(W("bz.zip"), 44, "bzip2 method")
    good = open(W("py-deflate9.zip"), "rb").read()
    # general purpose bit 5 (compressed patched data): in both headers, then in each alone
    for where, code in (("both", 44), ("central", 44), ("local", 43)):
        b = bytearray(good)
        if where != "local":
            b[good.find(b"PK\x01\x02") + 8] |= 0x20
        if where != "central":
            b[6] |= 0x20
        open(W("patch.zip"), "wb").write(bytes(b))
        expect_reject(W("patch.zip"), code, f"patch data flag, {where}")
    open(W("trail.zip"), "wb").write(good + b"x")
    expect_reject(W("trail.zip"), 40, "a byte after the end record")
    open(W("trunc.zip"), "wb").write(good[:-1])
    expect_reject(W("trunc.zip"), None, "truncated")
    # a CRC flipped in both headers: the data no longer matches
    b = bytearray(open(W("py-stored.zip"), "rb").read())
    with zipfile.ZipFile(io.BytesIO(bytes(b))) as zf:
        i = zf.getinfo("tiny.txt")
        loc, crc = i.header_offset, i.CRC
    cd = bytes(b).rfind(b"PK\x01\x02" + bytes(b[bytes(b).find(b"PK\x01\x02") + 4: bytes(b).find(b"PK\x01\x02") + 6]))
    struct.pack_into("<I", b, loc + 14, crc ^ 1)
    pos = bytes(b).find(b"PK\x01\x02")
    while pos >= 0:
        nlen = struct.unpack_from("<H", b, pos + 28)[0]
        if bytes(b[pos + 46: pos + 46 + nlen]) == b"tiny.txt":
            struct.pack_into("<I", b, pos + 16, crc ^ 1)
        pos = bytes(b).find(b"PK\x01\x02", pos + 4)
    open(W("crc.zip"), "wb").write(bytes(b))
    expect_reject(W("crc.zip"), 46, "wrong CRC")
    # an end record that counts fewer entries than the directory holds: none, or one less
    for n in (0, struct.unpack_from("<H", good, good.rfind(b"PK\x05\x06") + 10)[0] - 1):
        b = bytearray(good)
        struct.pack_into("<HH", b, good.rfind(b"PK\x05\x06") + 8, n, n)
        open(W("count.zip"), "wb").write(bytes(b))
        expect_reject(W("count.zip"), 52, f"end record counts {n} entries")
    # the central name differs from the local one
    b = bytearray(good)
    pos = bytes(b).find(b"PK\x01\x02")
    b[pos + 46] ^= 0x20
    open(W("name.zip"), "wb").write(bytes(b))
    expect_reject(W("name.zip"), None, "central and local names differ")
    print("   rejections: 9 escaping names (6 lookalikes accepted), encryption, bzip2, patch data, entry count, trailing byte, truncation, CRC, header mismatch")

    # ------------------------------------------------ gzip both ways
    blobs = {"text": files["docs/text-c.txt"], "json": files["data/data.json"], "jpg": files["img/photo.jpg"],
             "empty": b"", "zeros": files["zeros.bin"]}
    for tag, data in blobs.items():
        inp = W(f"g-{tag}")
        open(inp, "wb").write(data)
        for level in ([0, 1, 6, 9] if not QUICK else [1, 6]):
            for extra in ([], ["name.txt"], ["name.txt", "a comment", "hcrc"]):
                out = W(f"g-{tag}-{level}.gz")
                p = cli("gzip", inp, out, str(level), *extra)
                if p.returncode != 0:
                    fail(f"gzip {tag}: {p.stderr.decode()}")
                if gzip.decompress(open(out, "rb").read()) != data:
                    fail(f"python gzip of ours {tag} {level}")
                p = run(["gzip", "-dc", out])
                if p.returncode != 0 or p.stdout != data:
                    fail(f"system gzip -d of ours {tag} {level} {extra}")
                if extra:
                    p = run(["gzip", "-lN", out])
                    if b"name.txt" not in p.stdout:
                        fail("gzip -lN name")
                ok()
        for level in ["-1", "-6", "-9"]:
            gz = W(f"s-{tag}.gz")
            with open(gz, "wb") as o:
                subprocess.run(["gzip", "-c", "-N", level, inp], stdout=o, check=True)
            outp = W(f"s-{tag}.out")
            p = cli("gunzip", gz, outp)
            if p.returncode != 0 or open(outp, "rb").read() != data:
                fail(f"ours gunzip of system gzip {tag} {level}")
            ok()
    # multi-member, FEXTRA, rejections
    a, b2 = blobs["text"][:100000], blobs["json"][:50000]
    mm = gzip.compress(a, 6) + gzip.compress(b"", 1) + gzip.compress(b2, 9)
    open(W("mm.gz"), "wb").write(mm)
    p = cli("gunzip", W("mm.gz"), W("mm.out"))
    if p.returncode != 0 or open(W("mm.out"), "rb").read() != a + b2:
        fail("multi-member gunzip")
    ok()
    raw = zlib.compressobj(6, zlib.DEFLATED, -15)
    body = raw.compress(a) + raw.flush()
    fx = b"\x1f\x8b\x08\x04" + struct.pack("<I", 0) + b"\x00\x03" + struct.pack("<H", 6) + b"AB\x02\x00hi" + body + struct.pack("<II", zlib.crc32(a), len(a))
    open(W("fx.gz"), "wb").write(fx)
    p = cli("gunzip", W("fx.gz"), W("fx.out"))
    if p.returncode != 0 or open(W("fx.out"), "rb").read() != a:
        fail("FEXTRA gunzip")
    ok()
    for tag, bad, code in [("trailing", mm + b"\x00", 26), ("crc", mm[:-12] + bytes([mm[-12] ^ 1]) + mm[-11:], None),
                           ("reserved flag", mm[:3] + b"\x20" + mm[4:], 60), ("short", mm[:-1], None)]:
        open(W("bad.gz"), "wb").write(bad)
        p = cli("gunzip", W("bad.gz"), W("bad.out"))
        if p.returncode == 0:
            fail(f"gzip {tag} accepted")
        if code is not None and err_code(p) != code:
            fail(f"gzip {tag}: error {err_code(p)}, wanted {code}")
        ok()
    print("   gzip: ours -> python / gzip -d (levels, FNAME, FCOMMENT, FHCRC); gzip -N -> ours; multi-member, FEXTRA, 4 rejections")
    print(f"   {checks} differential checks passed")


main()
