#!/usr/bin/env python3
"""The benchmark corpora, deterministic: synthetic text in each script, written as words of
the script's common letters separated by spaces and punctuation the way the script uses
them (CJK without spaces, with its own punctuation), cut at a character boundary to at most
each size. Base64 inputs are random bytes and their standard encoding.

    bench/corpus.py OUTDIR        writes OUTDIR/<script>-<size>.utf8 (and .b64raw / .b64)

Scripts: ascii (English-like), latin (French-like: ~8% accented letters, all Latin-1),
cyrillic (Russian), greek, arabic, cjk (Chinese), emoji (emoji and spaces), mixed (each
paragraph another script). Sizes: 64, 4096, 65536, 1048576 bytes.
"""
import os
import random
import sys

SIZES = [64, 4096, 65536, 1 << 20]


def rng_words(rng, letters, n, space=" ", punct=(".", ",")):
    out = []
    total = 0
    while total < n:
        w = "".join(rng.choice(letters) for _ in range(rng.randint(2, 9)))
        s = w + (rng.choice(punct) if rng.random() < 0.08 else "") + space
        out.append(s)
        total += len(s)
        if rng.random() < 0.02:
            out.append("\n")
            total += 1
    return "".join(out)


def ascii_text(rng, n):
    return rng_words(rng, "etaoinshrdlucmfwypvbgkjqxz" + "etaoinsh", n)


def latin_text(rng, n):
    base = "etaoinsrlucdmpvqfbghjxyz" + "eeaaiinnrrss"
    acc = "éèàçêôîûùëïâœ"[:12]
    letters = base * 3 + acc
    return rng_words(rng, letters, n)


def cyrillic_text(rng, n):
    return rng_words(rng, "оеаинтсрвлкмдпуяыьгзбчйхжшюцщэфъё", n)


def greek_text(rng, n):
    return rng_words(rng, "αβγδεζηθικλμνξοπρστυφχψωάέήίόύώ", n)


def arabic_text(rng, n):
    return rng_words(rng, "اأبتثجحخدذرزسشصضطظعغفقكلمنهوية", n, punct=("،", "."))


def cjk_text(rng, n):
    common = [chr(c) for c in range(0x4E00, 0x4E00 + 3500)]
    out = []
    total = 0
    while total < n:
        out.append(rng.choice(common))
        total += 1
        r = rng.random()
        if r < 0.06:
            out.append("，")
            total += 1
        elif r < 0.09:
            out.append("。")
            total += 1
        elif r < 0.095:
            out.append("\n")
            total += 1
    return "".join(out)


def emoji_text(rng, n):
    em = [chr(c) for c in list(range(0x1F600, 0x1F64F)) + list(range(0x1F300, 0x1F3FF)) + list(range(0x1F90C, 0x1F9FF))]
    out = []
    total = 0
    while total < n:
        s = "".join(rng.choice(em) for _ in range(rng.randint(1, 4))) + " "
        out.append(s)
        total += len(s)
    return "".join(out)


GEN = {"ascii": ascii_text, "latin": latin_text, "cyrillic": cyrillic_text, "greek": greek_text,
       "arabic": arabic_text, "cjk": cjk_text, "emoji": emoji_text}


def mixed_text(rng, n):
    parts = []
    total = 0
    names = list(GEN)
    while total < n:
        p = GEN[rng.choice(names)](rng, rng.randint(200, 2000)) + "\n"
        parts.append(p)
        total += len(p.encode())
    return "".join(parts)


GEN["mixed"] = mixed_text


def cut(s, size):
    b = s.encode("utf-8")[:size]
    while b and (b[-1] & 0xC0) == 0x80:
        b = b[:-1]
    if b and b[-1] >= 0xC0:
        b = b[:-1]
    b.decode("utf-8")
    return b


def main(argv):
    out = argv[1]
    os.makedirs(out, exist_ok=True)
    for name, g in GEN.items():
        rng = random.Random(name)
        text = g(rng, (1 << 20) + 4096)
        for n in SIZES:
            b = cut(text, n)
            open(os.path.join(out, "%s-%d.utf8" % (name, n)), "wb").write(b)
    import base64
    rng = random.Random("base64")
    raw = bytes(rng.randrange(256) for _ in range(1 << 20))
    for n in SIZES:
        # the input sizes are those of the encoded text (64 characters, ...), the raw bytes 3/4 of it
        r = raw[:n // 4 * 3]
        open(os.path.join(out, "b64-%d.b64raw" % n), "wb").write(r)
        open(os.path.join(out, "b64-%d.b64" % n), "wb").write(base64.b64encode(r))
    print("corpus: %d files in %s" % (len(os.listdir(out)), out))


if __name__ == "__main__":
    main(sys.argv)
