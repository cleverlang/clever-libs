#!/usr/bin/env python3
"""The UTF-8 tables of src/laws.clvr (pairs of words) are the vectors of src/utf8.clvr."""
import os
import re
import sys
R = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "src")
u, l = open(os.path.join(R, "utf8.clvr")).read(), open(os.path.join(R, "laws.clvr")).read()
for k in "123":
    v = bytes(int(x) for x in re.search(rf"val t{k} = Vec<U8, 16>\(([^)]*)\)", u).group(1).split(","))
    w = b"".join(int(re.search(rf"const T{k}_{h}: U64 = (0x\w+?)u64", l).group(1), 16).to_bytes(8, "little") for h in ("LO", "HI"))
    if v != w:
        sys.exit(f"table {k} differs")
