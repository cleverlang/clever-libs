#!/usr/bin/env python3
"""Which RFC 8878 features do the test frames exercise? A header-only frame walker,
independent of the decoder under test.

    python3 -I tests/walk.py FILE.zst...

Walks every frame of every file (skippable frames, the frame header, the block headers;
in compressed blocks the literals section header, the Huffman tree description's form and
the sequences section's modes byte; no entropy decoding) and tallies each feature. Fails
(exit 1) when a feature the decoder must handle occurs zero times, so a corpus change
cannot silently stop testing it.
"""
import collections
import struct
import sys

REQUIRED = [
    "frame: content size", "frame: no content size", "frame: single segment", "frame: window descriptor",
    "frame: checksum", "frame: no checksum", "frame: skippable", "frame: several in one input",
    "block: raw", "block: rle", "block: compressed",
    "literals: raw", "literals: rle", "literals: huffman 1 stream", "literals: huffman 4 streams",
    "literals: treeless", "literals: two-symbol table", "weights: fse", "weights: direct",
    "sequences: none", "sequences: predefined", "sequences: rle", "sequences: fse", "sequences: repeat",
]


def walk(data, tally):
    p, frames = 0, 0
    while p + 4 <= len(data):
        magic = struct.unpack_from("<I", data, p)[0]
        if magic & 0xFFFFFFF0 == 0x184D2A50:
            tally["frame: skippable"] += 1
            size = struct.unpack_from("<I", data, p + 4)[0]
            p += 8 + size
            frames += 1
            continue
        if magic != 0xFD2FB528:
            return
        frames += 1
        fhd = data[p + 4]
        single, checksum, did, fcs = (fhd >> 5) & 1, (fhd >> 2) & 1, fhd & 3, fhd >> 6
        tally["frame: single segment" if single else "frame: window descriptor"] += 1
        tally["frame: checksum" if checksum else "frame: no checksum"] += 1
        has_fcs = fcs != 0 or single
        tally["frame: content size" if has_fcs else "frame: no content size"] += 1
        q = p + 5 + (0 if single else 1) + [0, 1, 2, 4][did] + ([1 if single else 0, 2, 4, 8][fcs])
        while q + 3 <= len(data):
            bh = data[q] | (data[q + 1] << 8) | (data[q + 2] << 16)
            last, kind, size = bh & 1, (bh >> 1) & 3, bh >> 3
            q += 3
            if kind == 0:
                tally["block: raw"] += 1; q += size
            elif kind == 1:
                tally["block: rle"] += 1; q += 1
            elif kind == 2:
                tally["block: compressed"] += 1
                block(data[q:q + size], tally)
                q += size
            else:
                return
            if last:
                break
        if checksum:
            q += 4
        p = q
    if frames > 1:
        tally["frame: several in one input"] += 1


def block(b, tally):
    if len(b) < 2:
        return
    t, sf = b[0] & 3, (b[0] >> 2) & 3
    if t in (0, 1):
        lh = 1 if sf in (0, 2) else (2 if sf == 1 else 3)
        n = (b[0] >> 3) if lh == 1 else ((b[0] | (b[1] << 8)) >> 4 if lh == 2 else (b[0] | (b[1] << 8) | (b[2] << 16)) >> 4)
        tally["literals: raw" if t == 0 else "literals: rle"] += 1
        p = lh + (n if t == 0 else 1)
    else:
        lhc = int.from_bytes(b[:5].ljust(5, b"\0"), "little")
        if sf <= 1:
            lh, n, cn = 3, (lhc >> 4) & 0x3FF, (lhc >> 14) & 0x3FF
        elif sf == 2:
            lh, n, cn = 4, (lhc >> 4) & 0x3FFF, (lhc >> 18) & 0x3FFF
        else:
            lh, n, cn = 5, (lhc >> 4) & 0x3FFFF, (lhc >> 22) & 0x3FFFF
        tally["literals: huffman 1 stream" if sf == 0 else "literals: huffman 4 streams"] += 1
        # the sections zstd/literals.clvr decodes with the two-symbol table (X2_MIN, X2_BITS)
        if sf != 0 and n >= 16384 and cn < n * 7 // 8:
            tally["literals: two-symbol table"] += 1
        if t == 3:
            tally["literals: treeless"] += 1
        elif lh < len(b):
            tally["weights: direct" if b[lh] >= 128 else "weights: fse"] += 1
        p = lh + cn
    if p >= len(b):
        return
    nb = b[p]
    if nb == 0:
        tally["sequences: none"] += 1
        return
    p += 1 if nb < 128 else (2 if nb < 255 else 3)
    if p >= len(b):
        return
    modes = b[p]
    for m in (modes >> 6, (modes >> 4) & 3, (modes >> 2) & 3):
        tally[["sequences: predefined", "sequences: rle", "sequences: fse", "sequences: repeat"][m]] += 1


def main():
    tally = collections.Counter()
    for path in sys.argv[1:]:
        walk(open(path, "rb").read(), tally)
    missing = [k for k in REQUIRED if tally[k] == 0]
    for k in REQUIRED:
        print(f"{tally[k]:8d}  {k}")
    print("coverage: every feature exercised" if not missing else f"coverage: MISSING {', '.join(missing)}")
    return 1 if missing else 0


if __name__ == "__main__":
    sys.exit(main())
