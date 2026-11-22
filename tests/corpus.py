#!/usr/bin/env python3
"""Deterministic test inputs and the .zst frames the reference tools make of them.

    python3 -I tests/corpus.py OUT [--quick]

writes OUT/raw/NAME (inputs: text, JSON lines, structured binary, random bytes, byte runs
and short-period patterns, every size class from 0 bytes to a few MiB) and OUT/zst/*.zst:
every input compressed by /opt/homebrew/bin/zstd at levels -5..19 (and --ultra 20..22 on a
few), with and without the content checksum, with and without the content size (from a
pipe), with long-distance matching; plus frames built here that the CLI never writes
(skippable frames, several frames in one input, empty frames, a frame of raw and RLE
blocks only). OUT/expect/NAME.zst.out is the content each .zst must decode to (the
input, or the concatenation for multi-frame files), never from the decoder under test.
"""
import os
import random
import struct
import subprocess
import sys

ZSTD = os.environ.get("ZSTD", "/opt/homebrew/bin/zstd")


def words(rng, n):
    vocab = [w for w in ("the of and to in is that for it as with was on be by this are "
             "frame block literal sequence offset match length huffman table state stream "
             "window checksum decoder encoder proof law trap bound verified clever zstd "
             "fun val var return if else while for until Bytes U64 U32 &mut").split()]
    out, size = [], 0
    while size < n:
        w = rng.choice(vocab) if rng.random() < 0.9 else "".join(rng.choice("abcdefghijklmnopqrstuvwxyz") for _ in range(rng.randint(3, 11)))
        sep = rng.choice([" ", " ", " ", ", ", ".\n", "\n", "; "])
        out.append(w + sep)
        size += len(w) + len(sep)
    return "".join(out).encode()[:n]


def json_lines(rng, n):
    out, size = [], 0
    i = 0
    while size < n:
        rec = ('{"id": %d, "name": "user%05d", "score": %d.%02d, "tags": ["%s", "%s"], "active": %s}\n'
               % (i, rng.randint(0, 99999), rng.randint(0, 1000), rng.randint(0, 99),
                  rng.choice(["a", "bb", "ccc", "zstd", "clever"]), rng.choice(["x", "yy", "proof"]),
                  rng.choice(["true", "false"]))).encode()
        out.append(rec)
        size += len(rec)
        i += 1
    return b"".join(out)[:n]


def records(rng, n):
    out = bytearray()
    t = 1700000000
    while len(out) < n:
        t += rng.randint(0, 3)
        out += struct.pack("<IHhqd", t, rng.randint(0, 50), rng.randint(-300, 300), rng.randint(0, 1 << 20), rng.random())
    return bytes(out[:n])


def runs(rng, n):
    out = bytearray()
    while len(out) < n:
        k = rng.choice([1, 2, 3, 4, 5, 6, 7, 9, 13, 16])
        pat = bytes(rng.randint(0, 255) for _ in range(k))
        out += pat * rng.randint(1, 600)
        out += bytes(rng.randint(0, 255) for _ in range(rng.randint(0, 40)))
    return bytes(out[:n])


def mixed(rng, n):
    gens = [words, json_lines, records, runs, lambda r, k: bytes(r.randint(0, 255) for _ in range(k))]
    out = bytearray()
    while len(out) < n:
        out += rng.choice(gens)(rng, rng.randint(1, 1 << 16))
    return bytes(out[:n])


def inputs(quick):
    rng = random.Random(8878)
    small = [0, 1, 2, 3, 7, 8, 9, 15, 16, 17, 31, 32, 33, 100, 255, 256, 1000, 4095, 4096]
    big = [65535, 65536, 65537, 131071, 131072, 131073, 300000]
    huge = [] if quick else [1 << 20, 3 << 20]
    # larger than the window of the fast levels (2^19): frames with a window descriptor,
    # whose offsets streaming decoders check against the window
    windowed = [1310720]
    out = {}
    for n in small:
        out[f"text{n}"] = words(rng, n)
    for n in big + huge:
        out[f"text{n}"] = words(rng, n)
        out[f"json{n}"] = json_lines(rng, n)
        out[f"rec{n}"] = records(rng, n)
        out[f"runs{n}"] = runs(rng, n)
        out[f"mixed{n}"] = mixed(rng, n)
    for n in windowed:
        out[f"mixed{n}"] = mixed(rng, n)
    out["random100000"] = bytes(rng.randint(0, 255) for _ in range(100000))
    # four symbols, the smallest byte values: Huffman literals whose weights take the
    # direct (4-bit) form, which libzstd prefers when the largest symbol is small
    out["sym4_65536"] = bytes(rng.choice(b"\x00\x01\x02\x03") for _ in range(65536))
    # a random block, then pieces of it separated by one byte: the second block's literals
    # are all that byte (RLE literals in a compressed block)
    r = bytes(rng.randint(0, 255) for _ in range(131072))
    pieces = list(range(0, 131072 - 1000, 1000))
    rng.shuffle(pieces)
    out["rlelit"] = r + b"".join(r[i:i + 1000] + b"Z" for i in pieces)
    out["zeros200000"] = bytes(200000)
    out["ones1000"] = b"\x01" * 1000
    return out


def zstd(args, data, path=None):
    """The CLI's frame of `data`; from the file `path` (holding `data`) when given, so the
    header records the content size, else from a pipe (no content size)."""
    if path is not None:
        return subprocess.run([ZSTD, "-q", "-c"] + args + [path], capture_output=True, check=True).stdout
    return subprocess.run([ZSTD, "-q", "-c"] + args, input=data, capture_output=True, check=True).stdout


def skippable(magic_low, payload):
    return struct.pack("<II", 0x184D2A50 | magic_low, len(payload)) + payload


def handmade(rng):
    """Frames the CLI does not write: (name, bytes, content)."""
    out = []
    # raw and RLE blocks only, a single-segment frame with a 1-byte content size
    def bh(last, kind, size):
        v = last | (kind << 1) | (size << 3)
        return struct.pack("<I", v)[:3]
    raw = b"hello, zstd"
    fr = struct.pack("<I", 0xFD2FB528) + bytes([0x20, len(raw) + 5]) + bh(0, 0, len(raw)) + raw + bh(1, 1, 5) + b"!"
    out.append(("raw_rle", fr, raw + b"!" * 5))
    # no content size, window descriptor, an empty last raw block
    fr2 = struct.pack("<I", 0xFD2FB528) + bytes([0x00, 0x00]) + bh(0, 0, 3) + b"abc" + bh(1, 0, 0)
    out.append(("nofcs_empty_last", fr2, b"abc"))
    # an empty frame
    fr3 = struct.pack("<I", 0xFD2FB528) + bytes([0x20, 0x00]) + bh(1, 0, 0)
    out.append(("empty_frame", fr3, b""))
    # skippable frames around and between real frames; all 16 magics
    a, b = words(rng, 5000), json_lines(rng, 9000)
    za, zb = zstd(["-3"], a), zstd(["-9", "--no-check"], b)   # from pipes: no content size
    multi = skippable(0, b"skip me") + za + skippable(15, bytes(300)) + zb + skippable(7, b"")
    out.append(("multi_skippable", multi, a + b))
    for k in range(16):
        out.append((f"skippable_only{k}", skippable(k, bytes([k]) * k), b""))
    # many frames of every level, back to back
    parts, content = [], b""
    for lvl in range(1, 20, 3):
        d = words(rng, 3000 + lvl * 100)
        parts.append(zstd([f"-{lvl}"], d))
        content += d
    out.append(("frames7", b"".join(parts), content))
    # a dictionary ID present in the header (no dictionary given): libzstd rejects it
    return out


def main():
    out = sys.argv[1]
    quick = "--quick" in sys.argv
    for d in ("raw", "zst", "expect"):
        os.makedirs(os.path.join(out, d), exist_ok=True)
    ins = inputs(quick)
    levels = [f"--fast={k}" for k in (5, 1)] + [f"-{k}" for k in range(1, 20)]
    if quick:
        levels = ["--fast=3", "-1", "-3", "-7", "-12", "-19"]
    n = 0
    for name, data in sorted(ins.items()):
        raw = os.path.join(out, "raw", name)
        with open(raw, "wb") as f:
            f.write(data)
        variants = [(lv.lstrip("-").replace("=", ""), [lv]) for lv in levels]
        variants += [("nocheck3", ["-3", "--no-check"]), ("nocheck19", ["-19", "--no-check"])]
        if len(data) >= 65536:
            variants += [("long", ["--long=24", "-6"]), ("ultra22", ["--ultra", "-22"]) if not quick else ("ultra20", ["--ultra", "-20"])]
        for tag, args in variants:
            z = zstd(args, data, raw)
            write(out, f"{name}.{tag}.zst", z, data)
            n += 1
        # from a pipe: no content size in the header
        z = subprocess.run(f"cat | {ZSTD} -q -c -5", shell=True, input=data, capture_output=True, check=True).stdout
        write(out, f"{name}.pipe.zst", z, data)
        n += 1
    rng = random.Random(1)
    for name, z, content in handmade(rng):
        write(out, f"hand_{name}.zst", z, content)
        n += 1
    print(f"{len(ins)} inputs, {n} frames in {out}/zst")


def write(out, name, z, content):
    with open(os.path.join(out, "zst", name), "wb") as f:
        f.write(z)
    with open(os.path.join(out, "expect", name + ".out"), "wb") as f:
        f.write(content)


if __name__ == "__main__":
    main()
