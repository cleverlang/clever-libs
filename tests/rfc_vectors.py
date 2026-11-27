#!/usr/bin/env python3
"""Extracts the examples of RFC 7541 Appendix C (C.2 .. C.6) from the RFC's text into
tests/vectors/rfc7541_c.txt, the line format tests/c/hpack_rfc.c reads:

    seq NAME TABLE_SIZE ENCODER_FLAGS     a sequence of blocks on one connection
    block NAME
    field NAME<TAB>VALUE                  the header list, in order
    never                                 (C.2.3) the field above is never indexed
    hex HEX                               the encoded block
    size N                                the dynamic table size after it
    end

The encoder flags make clever_hpack_encode take the RFC's choices (src/hpack_enc.clvr):
C.2.2 and the never-indexed C.2.3 as nghttp2 would, the others indexing every field, with
Huffman never (C.2, C.3, C.5) or always (C.4, C.6).

    tests/rfc_vectors.py out/rfc/rfc7541.txt [--check]
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "tests", "vectors", "rfc7541_c.txt")


def main(argv):
    text = open(argv[1], encoding="ascii").read()
    text = text[text.index("\nAppendix C.  Examples"):text.rindex("\nAuthors' Addresses")]
    # page breaks
    text = re.sub(r"\n\n\n\nPeon & Ruellan[^\n]*\n\x0c\nRFC 7541[^\n]*\n\n\n", "\n", text)
    lines = text.split("\n")
    blocks = []
    cur = None
    mode = None
    for ln in lines:
        m = re.match(r"^C\.(\d)\.(\d)\.\s+(.*)", ln)
        if m:
            cur = {"name": f"C.{m.group(1)}.{m.group(2)}", "fields": [], "hex": "", "size": None}
            blocks.append(cur)
            mode = None
            continue
        if cur is None:
            continue
        s = ln.strip()
        if s.startswith("Header list to encode"):
            mode = "fields"
        elif s.startswith("Hex dump of encoded data"):
            mode = "hex"
        elif s.lower().startswith("dynamic table"):
            mode = "table"
            if s.endswith("empty."):
                cur["size"] = 0
                mode = None
        elif s.startswith("Decoding process") or s.startswith("Decoded header list"):
            mode = "skip"
        elif mode == "fields" and s:
            k = s.index(": ", 1)
            cur["fields"].append((s[:k], s[k + 2:]))
        elif mode == "hex" and s:
            cur["hex"] += s.split("|")[0].replace(" ", "")
        elif mode == "table":
            mt = re.match(r"Table size:\s+(\d+)", s)
            if mt:
                cur["size"] = int(mt.group(1))
                mode = None
            elif s == "empty.":
                cur["size"] = 0
    out = []
    seqs = {}
    blocks = [b for b in blocks if b["name"][:3] != "C.1"]     # C.1: integers alone
    for b in blocks:
        seqs.setdefault(b["name"][:3], []).append(b)
    for seq, bs in seqs.items():
        table = 256 if seq in ("C.5", "C.6") else 4096
        huff = 2 if seq in ("C.4", "C.6") else 1
        for b in bs:
            assert b["fields"] and b["hex"] and b["size"] is not None, b["name"]
        # C.2's examples each start a connection of their own
        groups = [[b] for b in bs] if seq == "C.2" else [bs]
        for g in groups:
            index = 0 if g[0]["name"] in ("C.2.2", "C.2.3") else 1
            out.append(f"seq {g[0]['name'] if seq == 'C.2' else seq} {table} {huff | (index << 2)}")
            for b in g:
                out.append(f"block {b['name']}")
                for (n, v) in b["fields"]:
                    out.append(f"field {n}\t{v}")
                    if b["name"] == "C.2.3":
                        out.append("never")
                out.append(f"hex {b['hex']}")
                out.append(f"size {b['size']}")
                out.append("end")
    text = "\n".join(out) + "\n"
    if "--check" in argv:
        sys.exit(0 if open(OUT).read() == text else 1)
    open(OUT, "w").write(text)
    print(f"{len(blocks)} blocks -> {os.path.relpath(OUT, ROOT)}")


if __name__ == "__main__":
    main(sys.argv)
