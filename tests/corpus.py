#!/usr/bin/env python3
"""The decoder's test corpus: valid PNGs written by an independent encoder (this file, with
Python's zlib), covering

  every color type x every bit depth it allows x interlaced or not,
  every filter type (rows cycle through all five, so each appears on the first row too),
  edge dimensions (1x1, 1x17, 17x1, 13x19, ...), and larger ones,
  tRNS (gray, RGB, a palette's alphas) and PLTE (indexed; a suggested one for RGB),
  one IDAT or many (random split points, empty IDATs), zlib levels 0..9, strategies,
  window sizes 2^9..2^15, ancillary chunks before and after PLTE and after IDAT.

    python3 -I tests/corpus.py OUTDIR [--quick]

Writes OUTDIR/png/NAME.png and OUTDIR/manifest.txt (one line per file: name and features).
The expected pixels come from libpng (tests/c/pngcheck.c), not from this file.
"""
import os
import random
import struct
import sys
import zlib

ADAM7 = [(0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2)]
DEPTHS = {0: [1, 2, 4, 8, 16], 2: [8, 16], 3: [1, 2, 4, 8], 4: [8, 16], 6: [8, 16]}
CHANNELS = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}


def chunk(typ, data):
    return struct.pack(">I", len(data)) + typ + data + struct.pack(">I", zlib.crc32(typ + data) & 0xFFFFFFFF)


def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def filter_row(ft, row, prev, bpp):
    out = bytearray(len(row))
    for i, x in enumerate(row):
        a = row[i - bpp] if i >= bpp else 0
        b = prev[i] if prev is not None else 0
        c = prev[i - bpp] if prev is not None and i >= bpp else 0
        if ft == 0:
            p = 0
        elif ft == 1:
            p = a
        elif ft == 2:
            p = b
        elif ft == 3:
            p = (a + b) >> 1
        else:
            p = paeth(a, b, c)
        out[i] = (x - p) & 255
    return bytes(out)


def pack_row(samples, depth):
    """Samples (ints) of `depth` bits each, packed MSB first; 16-bit big-endian."""
    if depth == 8:
        return bytes(samples)
    if depth == 16:
        return b"".join(struct.pack(">H", s) for s in samples)
    out = bytearray((len(samples) * depth + 7) // 8)
    for i, s in enumerate(samples):
        bit = i * depth
        out[bit >> 3] |= s << (8 - depth - (bit & 7))
    return bytes(out)


def image(rng, w, h, ct, depth, style, npal):
    """Rows of samples (one list per row, channels interleaved)."""
    ch = CHANNELS[ct]
    maxv = (1 << depth) - 1 if ct != 3 else npal - 1
    rows = []
    for y in range(h):
        row = []
        for x in range(w):
            for k in range(ch):
                if style == 0:      # noise
                    v = rng.randint(0, maxv)
                elif style == 1:    # gradient with a little noise
                    v = ((x * 7 + y * 3 + k * 50) * maxv // max(1, 7 * w + 3 * h + 150)) + rng.randint(0, 2)
                    v = min(v, maxv)
                else:               # flat blocks (screenshot-like)
                    v = ((x // 5 + y // 3 + k) * 37) % (maxv + 1)
                row.append(v)
        rows.append(row)
    return rows


def encode(rng, w, h, ct, depth, interlace, style, opts):
    ch = CHANNELS[ct]
    bits = ch * depth
    bpp = max(1, bits // 8)
    npal = opts.get("npal", 0)
    rows = image(rng, w, h, ct, depth, style, npal)
    # the filtered data, pass by pass
    passes = [(0, 0, 1, 1)] if not interlace else ADAM7
    raw = bytearray()
    ftc = opts["ftstart"]
    for (x0, y0, dx, dy) in passes:
        pw = (w - x0 + dx - 1) // dx if w > x0 else 0
        ph = (h - y0 + dy - 1) // dy if h > y0 else 0
        if pw == 0 or ph == 0:
            continue
        prev = None
        for py in range(ph):
            y = y0 + py * dy
            samples = []
            for px in range(pw):
                x = x0 + px * dx
                samples.extend(rows[y][x * ch:(x + 1) * ch])
            line = pack_row(samples, depth)
            if opts["filters"] == "cycle":
                ft = ftc % 5
            elif opts["filters"] == "avgpaeth":
                # runs of Average and Paeth rows, mixed (the decoder's multi-row path), with
                # an occasional other filter breaking a run
                ft = rng.choice([3, 4]) if rng.random() < 0.95 else rng.randint(0, 2)
            else:
                ft = rng.randint(0, 4)
            ftc += 1
            raw.append(ft)
            raw += filter_row(ft, line, prev, bpp)
            prev = line
    co = zlib.compressobj(opts["level"], zlib.DEFLATED, opts["wbits"], 8, opts["strategy"])
    z = co.compress(bytes(raw)) + co.flush()
    out = bytearray(b"\x89PNG\r\n\x1a\n")
    out += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, depth, ct, 0, 0, interlace))
    if opts.get("anc_early"):
        out += chunk(b"gAMA", struct.pack(">I", 45455))
    if ct == 3 or opts.get("suggested_plte"):
        n = npal if ct == 3 else rng.randint(1, 256)
        out += chunk(b"PLTE", bytes(rng.randint(0, 255) for _ in range(3 * n)))
    if opts.get("trns"):
        if ct == 0:
            v = rows[rng.randrange(h)][rng.randrange(w)] if rng.random() < 0.8 else rng.randint(0, (1 << depth) - 1)
            out += chunk(b"tRNS", struct.pack(">H", v))
        elif ct == 2:
            y, x = rng.randrange(h), rng.randrange(w)
            out += chunk(b"tRNS", struct.pack(">HHH", *rows[y][x * 3:x * 3 + 3]))
        elif ct == 3:
            out += chunk(b"tRNS", bytes(rng.randint(0, 255) for _ in range(rng.randint(1, npal))))
    if opts.get("anc_mid"):
        out += chunk(b"tEXt", b"Comment\x00clever-png test corpus")
        out += chunk(b"prVt", bytes(rng.randint(0, 255) for _ in range(rng.randint(0, 40))))
    # IDAT: one chunk, or split at random points (some empty)
    if opts["idat"] == 1:
        out += chunk(b"IDAT", z)
    else:
        pos = 0
        while pos < len(z):
            k = rng.choice([0, 1, 2, 7, 100, 1000, 8192, len(z)])
            out += chunk(b"IDAT", z[pos:pos + k])
            pos += k
        if rng.random() < 0.3:
            out += chunk(b"IDAT", b"")
    if opts.get("anc_late"):
        out += chunk(b"tEXt", b"Author\x00nobody")
    out += chunk(b"IEND", b"")
    return bytes(out)


def main():
    outdir = sys.argv[1]
    quick = "--quick" in sys.argv
    os.makedirs(os.path.join(outdir, "png"), exist_ok=True)
    rng = random.Random(1950)
    dims = [(1, 1), (1, 17), (17, 1), (2, 2), (3, 5), (7, 7), (8, 8), (9, 9), (13, 19), (16, 3), (31, 33), (64, 5),
            (100, 37), (5, 100)]
    if not quick:
        dims += [(255, 3), (257, 5), (300, 200), (1, 300), (513, 2)]
    strategies = [zlib.Z_DEFAULT_STRATEGY, zlib.Z_FILTERED, zlib.Z_HUFFMAN_ONLY, zlib.Z_RLE, zlib.Z_FIXED]
    manifest = []
    n = 0
    for ct, depths in DEPTHS.items():
        for depth in depths:
            for interlace in (0, 1):
                for di, (w, h) in enumerate(dims):
                    reps = 1 if quick else 2
                    for rep in range(reps):
                        style = (di + rep) % 3
                        opts = {
                            "filters": "cycle" if (di + rep) % 2 == 0 else "random",
                            "ftstart": rng.randint(0, 4),
                            "level": rng.randint(0, 9),
                            "strategy": strategies[rng.randrange(5)],
                            "wbits": rng.choice([9, 10, 12, 15, 15, 15]),
                            "idat": 1 if rng.random() < 0.5 else 2,
                            "npal": rng.randint(1, 1 << depth) if ct == 3 else 0,
                            "trns": ct in (0, 2, 3) and rng.random() < 0.5,
                            "suggested_plte": ct in (2, 6) and rng.random() < 0.2,
                            "anc_early": rng.random() < 0.2,
                            "anc_mid": rng.random() < 0.2,
                            "anc_late": rng.random() < 0.2,
                        }
                        data = encode(rng, w, h, ct, depth, interlace, style, opts)
                        name = f"c{ct}d{depth}i{interlace}_{w}x{h}_{n}"
                        with open(os.path.join(outdir, "png", name + ".png"), "wb") as f:
                            f.write(data)
                        feats = [f"ct={ct}", f"depth={depth}", f"interlace={interlace}", f"size={w}x{h}",
                                 f"filters={opts['filters']}", f"level={opts['level']}", f"wbits={opts['wbits']}",
                                 f"idat={'many' if opts['idat'] == 2 else 'one'}"]
                        feats += [k for k in ("trns", "suggested_plte", "anc_early", "anc_mid", "anc_late") if opts[k]]
                        manifest.append(name + " " + " ".join(feats))
                        n += 1
    # Average/Paeth runs at widths around each multi-row group (16, 4 and 2 rows: widths
    # where a row has R - 1, R and R + 1 pixels), after the images above so they keep their
    # bytes
    ap_dims = [(1, 40), (2, 40), (3, 40), (4, 40), (5, 40), (15, 40), (16, 40), (17, 40), (31, 70), (64, 37)]
    if not quick:
        ap_dims += [(257, 50), (1000, 33)]
    for ct, depths in DEPTHS.items():
        for depth in depths:
            for interlace in (0, 0, 1):
                for (w, h) in ap_dims:
                    opts = {"filters": "avgpaeth", "ftstart": 0, "level": rng.randint(0, 9),
                            "strategy": strategies[rng.randrange(5)], "wbits": 15,
                            "idat": 1 if rng.random() < 0.5 else 2,
                            "npal": rng.randint(1, 1 << depth) if ct == 3 else 0,
                            "trns": ct in (0, 2, 3) and rng.random() < 0.5}
                    data = encode(rng, w, h, ct, depth, interlace, rng.randrange(3), opts)
                    name = f"c{ct}d{depth}i{interlace}_{w}x{h}_{n}"
                    with open(os.path.join(outdir, "png", name + ".png"), "wb") as f:
                        f.write(data)
                    manifest.append(f"{name} ct={ct} depth={depth} interlace={interlace} size={w}x{h} filters=avgpaeth")
                    n += 1
    with open(os.path.join(outdir, "manifest.txt"), "w") as f:
        f.write("\n".join(manifest) + "\n")
    print(f"corpus: {n} PNGs in {outdir}/png")


if __name__ == "__main__":
    main()
