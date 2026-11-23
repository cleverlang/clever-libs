#!/usr/bin/env python3
"""The generated JPEG corpus: synthetic images through libjpeg-turbo's cjpeg (and jpegtran)
with every option that changes the stream's structure.

    tests/corpus.py OUT_DIR [--quick]

Writes OUT_DIR/jpg/*.jpg. Images: gradients, noise, flat areas, sharp edges, at sizes around
the multiples of 8 and 16 and at 1 and 2 pixels. Variants: quality 1..100, sampling 4:4:4,
4:2:2, 4:2:0, 4:4:0, 4:1:1, 4:1:0 and unusual factors, grayscale, RGB (Adobe marker),
progressive, restart intervals in MCUs and rows, optimized tables, non-interleaved scans.
"""
import os
import random
import subprocess
import sys

CJPEG = os.environ.get("CJPEG", "/opt/homebrew/opt/jpeg-turbo/bin/cjpeg")
JPEGTRAN = os.environ.get("JPEGTRAN", "/opt/homebrew/opt/jpeg-turbo/bin/jpegtran")


def image(kind, w, h, rng):
    px = bytearray(w * h * 3)
    for y in range(h):
        for x in range(w):
            o = (y * w + x) * 3
            if kind == "grad":
                px[o] = (x * 255) // max(1, w - 1)
                px[o + 1] = (y * 255) // max(1, h - 1)
                px[o + 2] = ((x + y) * 255) // max(1, w + h - 2)
            elif kind == "noise":
                px[o] = rng.randrange(256); px[o + 1] = rng.randrange(256); px[o + 2] = rng.randrange(256)
            elif kind == "flat":
                px[o] = 200; px[o + 1] = 30; px[o + 2] = 90
            elif kind == "edges":
                v = 255 if ((x // 3) + (y // 5)) % 2 else 0
                px[o] = v; px[o + 1] = 255 - v; px[o + 2] = v if x % 7 else 128
            elif kind == "photo":
                # smooth structure plus mild noise: the statistics of a photograph
                import math
                a = 128 + 80 * math.sin(x / 9.0) * math.cos(y / 13.0) + rng.gauss(0, 6)
                b = 128 + 60 * math.sin((x + y) / 17.0) + rng.gauss(0, 6)
                c = 128 + 90 * math.cos(x / 23.0 - y / 7.0) + rng.gauss(0, 6)
                px[o] = max(0, min(255, int(a))); px[o + 1] = max(0, min(255, int(b))); px[o + 2] = max(0, min(255, int(c)))
            elif kind == "extreme":
                v = rng.choice((0, 255))
                px[o] = v; px[o + 1] = rng.choice((0, 255)); px[o + 2] = rng.choice((0, 255))
    return b"P6\n%d %d\n255\n" % (w, h) + bytes(px)


def run(args, data, out):
    r = subprocess.run(args, input=data, capture_output=True)
    if r.returncode != 0:
        sys.stderr.write("corpus: %s: %s\n" % (" ".join(args), r.stderr.decode(errors="replace")))
        sys.exit(1)
    with open(out, "wb") as f:
        f.write(r.stdout)


def main(argv):
    out = os.path.join(argv[1], "jpg")
    quick = "--quick" in argv
    os.makedirs(out, exist_ok=True)
    rng = random.Random(20261124)
    n = 0
    sizes = [(1, 1), (2, 2), (3, 1), (1, 9), (7, 7), (8, 8), (9, 9), (15, 17), (16, 16), (17, 15), (31, 33), (32, 32),
             (33, 31), (48, 24), (63, 65), (64, 64), (65, 63), (100, 75), (127, 129), (161, 97), (255, 3), (3, 255)]
    if quick:
        sizes = [(1, 1), (2, 2), (7, 7), (8, 8), (9, 9), (16, 16), (17, 15), (33, 31), (64, 64), (65, 63), (100, 75), (161, 97)]
    samples = ["1x1", "2x1", "2x2", "1x2", "4x1", "4x2", "2x1,1x1,1x1", "1x1,2x1,2x1", "1x2,1x1,1x1", "2x2,2x1,1x2",
               "3x1", "3x2,1x1,1x1", "2x1,2x1,2x1", "1x1,2x2,2x2", "2x1,1x2,1x1", "4x1,2x1,1x1", "2x4,1x1,1x1", "1x3,1x1,1x1",
               "4x1,2x2,1x1", "2x2,1x1,2x2"]
    kinds = ["grad", "noise", "flat", "edges", "photo", "extreme"]
    scans_noninterleaved = "0;\n1;\n2;\n"
    scans_mixed = "0;\n1 2;\n"
    scans_prog_odd = ("0 1 2: 0 0 0 1;\n0: 1 5 0 2;\n2: 1 63 0 1;\n1: 1 63 0 1;\n0: 6 63 0 2;\n0: 1 63 2 1;\n"
                      "0 1 2: 0 0 1 0;\n2: 1 63 1 0;\n1: 1 63 1 0;\n0: 1 63 1 0;\n")
    scans_prog_partial = "0 1 2: 0 0 0 1;\n0: 1 5 0 0;\n"
    scans_prog_dc_split = "0: 0 0 0 0;\n1 2: 0 0 0 0;\n0: 1 63 0 0;\n1: 1 63 0 0;\n2: 1 63 0 0;\n"
    sdir = os.path.join(argv[1], "scans")
    os.makedirs(sdir, exist_ok=True)
    scripts = {}
    for name, text in (("nonint", scans_noninterleaved), ("mixed", scans_mixed), ("podd", scans_prog_odd),
                       ("ppart", scans_prog_partial), ("pdc", scans_prog_dc_split)):
        scripts[name] = os.path.join(sdir, name + ".txt")
        with open(scripts[name], "w") as f:
            f.write(text)
    for (w, h) in sizes:
        for kind in kinds:
            if quick and kind in ("flat", "extreme") and (w, h) not in ((8, 8), (17, 15)):
                continue
            ppm = image(kind, w, h, rng)
            variants = []
            for s in samples:
                q = rng.choice((1, 10, 25, 50, 75, 85, 90, 95, 100))
                variants.append((["-quality", str(q), "-sample", s], "s%s-q%d" % (s.replace(",", "_"), q)))
            for q in (1, 5, 50, 100):
                variants.append((["-quality", str(q)], "q%d" % q))
            variants.append((["-quality", "90", "-progressive"], "prog"))
            variants.append((["-quality", "30", "-progressive", "-sample", "1x1"], "prog444"))
            variants.append((["-quality", "97", "-progressive", "-sample", "2x1"], "prog422"))
            variants.append((["-quality", "80", "-progressive", "-restart", "1"], "prog-r1"))
            variants.append((["-quality", "80", "-progressive", "-restart", "3B"], "prog-r3b"))
            variants.append((["-quality", "80", "-grayscale"], "gray"))
            variants.append((["-quality", "80", "-grayscale", "-progressive"], "grayprog"))
            variants.append((["-quality", "80", "-rgb"], "rgb"))
            variants.append((["-quality", "80", "-rgb", "-progressive"], "rgbprog"))
            variants.append((["-quality", "80", "-optimize"], "opt"))
            variants.append((["-quality", "100", "-optimize", "-sample", "1x1"], "opt444q100"))
            variants.append((["-quality", "80", "-restart", "1"], "r1"))
            variants.append((["-quality", "80", "-restart", "1B"], "r1b"))
            variants.append((["-quality", "80", "-restart", "2B", "-sample", "1x1"], "r2b"))
            variants.append((["-quality", "80", "-restart", "7B"], "r7b"))
            variants.append((["-quality", "80", "-scans", scripts["nonint"]], "nonint"))
            variants.append((["-quality", "80", "-scans", scripts["nonint"], "-restart", "2B"], "nonint-r2b"))
            variants.append((["-quality", "80", "-scans", scripts["mixed"]], "mixed"))
            variants.append((["-quality", "80", "-scans", scripts["podd"]], "podd"))
            variants.append((["-quality", "80", "-scans", scripts["podd"], "-sample", "1x1", "-restart", "2B"], "podd444r"))
            variants.append((["-quality", "80", "-scans", scripts["ppart"]], "ppart"))
            variants.append((["-quality", "80", "-scans", scripts["pdc"]], "pdc"))
            variants.append((["-quality", "80", "-arithmetic"], "arith"))
            variants.append((["-quality", "80", "-baseline", "-qtables", "/dev/null"], None))
            if quick:
                variants = [v for k, v in enumerate(variants) if v[1] and (k % 3 == (w + h) % 3 or v[1] in
                            ("prog", "gray", "rgb", "r1", "r1b", "nonint", "podd", "q50", "s2x2-q", "arith", "ppart"))]
            for args, name in variants:
                if name is None:
                    continue
                path = os.path.join(out, "%s-%dx%d-%s.jpg" % (kind, w, h, name))
                if not os.path.exists(path):
                    run([CJPEG] + args, ppm, path)
                n += 1
    print("corpus: %d files in %s" % (n, out))


if __name__ == "__main__":
    main(sys.argv)
