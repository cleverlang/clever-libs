#!/usr/bin/env python3
"""The benchmark corpus, from local public sources at pinned versions (nothing downloaded):

  src    a tar of cleverlang's Clever/, lib/ and docs/ (Lean, Clever and Markdown source)
         at commit CLEVERLANG_COMMIT (`git archive`)
  json   every tests/vectors/**/*.json of cleverlang at that commit, concatenated
         (Project Wycheproof, NIST ACVP and RFC test vectors)
  bin    libleanshared.dylib of the Lean toolchain LEAN_VERSION (a Mach-O shared library)
  mixed  16 KiB pieces of the three, in turn (a Silesia-like mix, mixed at every size)

Each is cut to 64 KiB, 1 MiB and 4 MiB (json has about 3 MiB in all; its 4 MiB file is
all of it). Writes OUT/NAME-SIZE and prints the SHA-256 of each.

    python3 -I bench/corpus.py OUT [CLEVERLANG_DIR]
"""
import glob
import hashlib
import os
import subprocess
import sys

CLEVERLANG_COMMIT = "8fcf470c8c4c5005b3a6ba29402841d74b7c9e8c"
LEAN_VERSION = "leanprover--lean4---v4.34.0"
SIZES = [("64k", 64 << 10), ("1m", 1 << 20), ("4m", 4 << 20)]


def main():
    out = sys.argv[1]
    lang = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "cleverlang")
    os.makedirs(out, exist_ok=True)
    src = subprocess.run(["git", "-C", lang, "archive", "--format=tar", CLEVERLANG_COMMIT, "Clever", "lib", "docs"],
                         capture_output=True, check=True).stdout
    names = subprocess.run(["git", "-C", lang, "ls-tree", "-r", "--name-only", CLEVERLANG_COMMIT, "tests/vectors"],
                           capture_output=True, text=True, check=True).stdout.split()
    js = b"".join(subprocess.run(["git", "-C", lang, "show", f"{CLEVERLANG_COMMIT}:{n}"], capture_output=True, check=True).stdout
                  for n in sorted(names) if n.endswith(".json"))
    lean = os.path.expanduser(f"~/.elan/toolchains/{LEAN_VERSION}/lib/lean/libleanshared.dylib")
    binary = open(lean, "rb").read()
    piece = 16 << 10
    mixed = bytearray()
    k = 0
    while len(mixed) < (4 << 20):
        for s in (src, js, binary):
            off = (k * piece) % max(1, len(s) - piece)
            mixed += s[off:off + piece]
        k += 1
    for name, data in (("src", src), ("json", js), ("bin", binary), ("mixed", bytes(mixed))):
        for tag, size in SIZES:
            part = data[:size]
            path = os.path.join(out, f"{name}-{tag}")
            with open(path, "wb") as f:
                f.write(part)
            print(f"{name}-{tag} {len(part)} {hashlib.sha256(part).hexdigest()}")


if __name__ == "__main__":
    main()
