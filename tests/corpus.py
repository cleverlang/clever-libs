#!/usr/bin/env python3
"""Deterministic test inputs and the LZ4 frames the reference tool makes of them.

    python3 -I tests/corpus.py OUT [--quick]

writes OUT/raw/NAME (inputs: text, JSON lines, structured binary, random bytes, byte runs
and short-period patterns, at every size around LZ4's thresholds: 12 and 13 bytes, the
64 KiB + 11 table switch, the frame block sizes) and OUT/lz4/*.lz4: every input compressed
by /opt/homebrew/bin/lz4 (1.11.1) at levels 1 to 12 and --fast, block sizes 4 to 7 and
custom ones, independent and linked blocks, with and without block checksums, the
content checksum and the content size; plus frames built here that the CLI never
writes (skippable frames, several frames in one input, empty frames, frames of
uncompressed blocks, a dictionary ID, a recorded content size of 0). OUT/expect/NAME.lz4.out
is the content each frame must decode to (the input, or the concatenation), never from
the decoder under test.
"""
import os
import random
import struct
import subprocess
import sys

LZ4 = os.environ.get("LZ4", "/opt/homebrew/bin/lz4")
MAGIC = 0x184D2204


def words(rng, n):
    vocab = ("the of and to in is that for it as with was on be by this are frame block "
             "literal sequence offset match length token window checksum decoder encoder "
             "proof law trap bound verified clever lz4 fun val var return if else while "
             "for until Bytes U64 U32 &mut").split()
    out, size = [], 0
    while size < n:
        w = rng.choice(vocab) if rng.random() < 0.9 else "".join(rng.choice("abcdefghijklmnopqrstuvwxyz") for _ in range(rng.randint(3, 11)))
        sep = rng.choice([" ", " ", " ", ", ", ".\n", "\n", "; "])
        out.append(w + sep)
        size += len(w) + len(sep)
    return "".join(out).encode()[:n]


def json_lines(rng, n):
    out, size, i = [], 0, 0
    while size < n:
        rec = ('{"id": %d, "name": "user%05d", "score": %d.%02d, "tags": ["%s", "%s"], "active": %s}\n'
               % (i, rng.randint(0, 99999), rng.randint(0, 1000), rng.randint(0, 99),
                  rng.choice(["a", "bb", "ccc", "lz4", "clever"]), rng.choice(["x", "yy", "proof"]),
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
    # short periods (1 to 16: every offset below 16 the decoder copies by lookup) and runs
    out = bytearray()
    while len(out) < n:
        k = rng.choice([1, 2, 3, 4, 5, 6, 7, 8, 9, 11, 13, 15, 16, 17, 31])
        pat = bytes(rng.randint(0, 255) for _ in range(k))
        out += pat * rng.randint(1, 600)
        out += bytes(rng.randint(0, 255) for _ in range(rng.randint(0, 40)))
    return bytes(out[:n])


def random_bytes(rng, n):
    return bytes(rng.getrandbits(8) for _ in range(n))


def mixed(rng, n):
    gens = [words, json_lines, records, runs, random_bytes]
    out = bytearray()
    while len(out) < n:
        out += rng.choice(gens)(rng, rng.randint(1, 1 << 16))
    return bytes(out[:n])


SIZES = [0, 1, 4, 5, 11, 12, 13, 14, 15, 16, 17, 31, 32, 33, 63, 64, 65, 100, 255, 256, 1000,
         4095, 4096, 65535, 65536, 65546, 65547, 65548, 131072, 300000]


def inputs(quick):
    rng = random.Random(14)
    out = {}
    gens = [("text", words), ("json", json_lines), ("rec", records), ("runs", runs), ("random", random_bytes), ("mixed", mixed)]
    for n in SIZES:
        for name, g in gens:
            if quick and n > 65548 and name not in ("text", "mixed"):
                continue
            out[f"{name}{n}"] = g(rng, n)
    out["zeros200000"] = bytes(200000)
    out["ones1000"] = b"\xff" * 1000
    big = [("text", words, 1 << 20), ("mixed", mixed, 1 << 20)] if quick else \
          [("text", words, 1 << 20), ("mixed", mixed, 1 << 20), ("json", json_lines, 1 << 20),
           ("rec", records, 3 << 20), ("runs", runs, 1 << 20), ("text", words, 5 << 20)]
    for name, g, n in big:
        out[f"{name}{n}"] = g(rng, n)
    return out


# ---------------------------------------------------------------- XXH32 (the spec's)

P1, P2, P3, P4, P5 = 0x9E3779B1, 0x85EBCA77, 0xC2B2AE3D, 0x27D4EB2F, 0x165667B1
M = 0xFFFFFFFF


def rotl(x, r):
    return ((x << r) | (x >> (32 - r))) & M


def xxh32(b, seed=0):
    n, i = len(b), 0
    if n >= 16:
        v = [(seed + P1 + P2) & M, (seed + P2) & M, seed, (seed - P1) & M]
        while i + 16 <= n:
            for k in range(4):
                lane = struct.unpack_from("<I", b, i + 4 * k)[0]
                v[k] = (rotl((v[k] + lane * P2) & M, 13) * P1) & M
            i += 16
        h = (rotl(v[0], 1) + rotl(v[1], 7) + rotl(v[2], 12) + rotl(v[3], 18)) & M
    else:
        h = (seed + P5) & M
    h = (h + n) & M
    while i + 4 <= n:
        h = (rotl((h + struct.unpack_from("<I", b, i)[0] * P3) & M, 17) * P4) & M
        i += 4
    while i < n:
        h = (rotl((h + b[i] * P5) & M, 11) * P1) & M
        i += 1
    h ^= h >> 15
    h = (h * P2) & M
    h ^= h >> 13
    h = (h * P3) & M
    h ^= h >> 16
    return h


# ---------------------------------------------------------------- hand-built frames

def header(flg, bd, csize=None, dict_id=None):
    desc = bytes([flg, bd])
    if csize is not None:
        desc += struct.pack("<Q", csize)
    if dict_id is not None:
        desc += struct.pack("<I", dict_id)
    return struct.pack("<I", MAGIC) + desc + bytes([(xxh32(desc) >> 8) & 0xFF])


def raw_frame(data, block=65536, bck=False, cck=False, csize=None, dict_id=None, bsid=4):
    """a frame of uncompressed blocks only"""
    flg = 0x40 | 0x20 | (0x10 if bck else 0) | (0x08 if csize is not None else 0) | (0x04 if cck else 0) | (0x01 if dict_id is not None else 0)
    out = bytearray(header(flg, bsid << 4, csize, dict_id))
    for i in range(0, len(data), block):
        chunk = data[i:i + block]
        out += struct.pack("<I", len(chunk) | 0x80000000) + chunk
        if bck:
            out += struct.pack("<I", xxh32(chunk))
    out += struct.pack("<I", 0)
    if cck:
        out += struct.pack("<I", xxh32(data))
    return bytes(out)


def skippable(k, payload):
    return struct.pack("<II", 0x184D2A50 + k, len(payload)) + payload


def run_lz4(args, data):
    return subprocess.run([LZ4, "-q", "-c", *args], input=data, capture_output=True, check=True).stdout


def main():
    out = sys.argv[1]
    quick = "--quick" in sys.argv
    for sub in ("raw", "lz4", "expect"):
        os.makedirs(os.path.join(out, sub), exist_ok=True)
    ins = inputs(quick)
    frames = {}
    for name, data in ins.items():
        with open(os.path.join(out, "raw", name), "wb") as f:
            f.write(data)
        variants = [("1", ["-1"]), ("9", ["-9"]), ("12", ["-12"]), ("fast5", ["--fast=5"])]
        if not quick or len(data) <= 65548:
            variants += [("3", ["-3"]), ("10", ["-10"]), ("B4D", ["-B4", "-BD"]), ("B5", ["-B5", "-BX"]),
                         ("B6D9", ["-B6", "-BD", "-9"]), ("nocrc", ["--no-frame-crc"]),
                         ("csize", ["--content-size", "-BX"]), ("b1000", ["-B1000", "-BD"]),
                         ("b32", ["-B32", "-BX"]), ("decspeed", ["--favor-decSpeed", "-11"])]
        for tag, args in variants:
            frames[f"{name}.{tag}"] = (run_lz4(args, data), data)
    # frames the CLI does not write
    rng = random.Random(7)
    t = words(rng, 200000)
    frames["hand_raw_blocks"] = (raw_frame(t, bck=True, cck=True, csize=len(t)), t)
    frames["hand_raw_small_blocks"] = (raw_frame(t[:5000], block=97, cck=True), t[:5000])
    frames["hand_dict_id"] = (raw_frame(t[:1000], dict_id=0xC1EAE5, cck=True), t[:1000])
    frames["hand_csize_zero"] = (raw_frame(t[:3000], csize=0), t[:3000])
    frames["hand_empty"] = (raw_frame(b""), b"")
    frames["hand_empty_cck"] = (raw_frame(b"", cck=True, csize=None), b"")
    frames["hand_skippable_first"] = (skippable(5, b"user data") + run_lz4(["-1"], t[:9000]), t[:9000])
    frames["hand_skippable_only"] = (skippable(15, b""), b"")
    multi = run_lz4(["-1"], t[:4000]) + skippable(0, bytes(100)) + run_lz4(["-12", "-BD", "-B4"], t[4000:90000]) + raw_frame(t[90000:91000])
    frames["hand_multi"] = (multi, t[:91000])
    frames["hand_two_empty"] = (run_lz4(["-1"], b"") + run_lz4(["-9"], b""), b"")
    for name, (z, data) in frames.items():
        with open(os.path.join(out, "lz4", name + ".lz4"), "wb") as f:
            f.write(z)
        with open(os.path.join(out, "expect", name + ".lz4.out"), "wb") as f:
            f.write(data)
    print(f"corpus: {len(ins)} inputs, {len(frames)} frames in {out}")


if __name__ == "__main__":
    main()
