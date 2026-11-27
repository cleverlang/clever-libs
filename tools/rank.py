#!/usr/bin/env python3
"""Writes src/rank.clvr: the rank of each byte by its frequency in a corpus (0 = rarest,
255 = commonest), which the prefilter compiler uses to pick rare bytes of literals.

The corpus is the text of a cleverlang checkout at a pinned commit (source code in several
languages, Markdown prose, JSON, Python, C): `git show COMMIT:PATH` of every file under
docs/, lib/ and examples/ smaller than 1 MiB.

    tools/rank.py [CLEVERLANG] [COMMIT]
"""
import os, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
lang = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "..", "cleverlang")
commit = sys.argv[2] if len(sys.argv) > 2 else "2dc97bc7"
files = subprocess.run(["git", "-C", lang, "ls-tree", "-r", "--name-only", commit], capture_output=True, text=True, check=True).stdout.split()
counts = [0] * 256
total = 0
for f in sorted(files):
    if not f.split("/")[0] in ("docs", "lib", "examples"):
        continue
    data = subprocess.run(["git", "-C", lang, "show", f"{commit}:{f}"], capture_output=True, check=True).stdout
    if len(data) > 1 << 20:
        continue
    for b in data:
        counts[b] += 1
    total += len(data)
order = sorted(range(256), key=lambda b: (counts[b], b))
rank = [0] * 256
for r, b in enumerate(order):
    rank[b] = r
# Bytes past ASCII: memchr's default ranking (memchr's packedpair/default_rank.rs, Unlicense
# or MIT; the version tests/oracle pins). This corpus has almost no text outside ASCII, so
# its counts say nothing about which continuation bytes are rare in other scripts (capital
# letters are; the commonest lowercase letters are not). memchr ranks every UTF-8 leading
# byte as the commonest.
import re as _re
_lock = open(os.path.join(ROOT, "tests", "oracle", "Cargo.lock")).read()
_ver = _re.search(r'name = "memchr"\nversion = "([^"]+)"', _lock).group(1)
_reg = os.path.expanduser("~/.cargo/registry/src")
_src = None
for _idx in sorted(os.listdir(_reg)):
    _f = os.path.join(_reg, _idx, f"memchr-{_ver}", "src", "arch", "all", "packedpair", "default_rank.rs")
    if os.path.exists(_f):
        _src = open(_f).read()
memchr_rank = [int(x) for x in _re.findall(r"^\s*(\d+),", _src, _re.M)]
assert len(memchr_rank) == 256
for b in range(0x80, 256):
    rank[b] = memchr_rank[b]
rows = []
for i in range(0, 256, 16):
    rows.append("  " + ", ".join(f"{rank[b]}u8" for b in range(i, i + 16)))
out = f"""package regex

// The rank of each byte by frequency (0 rarest, 255 commonest): ASCII measured over {total}
// bytes of cleverlang {commit} (docs, lib, examples), the bytes past ASCII memchr {_ver}'s
// default ranking: tools/rank.py writes this file.
const BYTE_RANK: Array<U8, 256> = [
{(","+chr(10)).join(rows)}
]

// UTF-8 leading bytes (0xC2..0xF4) rank as the commonest, whatever the corpus says (memchr's
// default ranking does the same): one is shared by every character of its block, so in text
// of that script it is everywhere, while the continuation byte after it names the character.
fun byteRank(b: U64): U64 = if (b >= 0xC2u64 && b <= 0xF4u64) {{ 255u64 }} else {{ BYTE_RANK[b & 255u64].toU64() }}
"""
open(os.path.join(ROOT, "src", "rank.clvr"), "w").write(out)
print(f"{total} bytes; commonest: {[chr(b) for b in order[-8:]]}, ranks of a,e,space: {rank[97]}, {rank[101]}, {rank[32]}")
