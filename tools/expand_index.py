#!/usr/bin/env python3
"""Rewrites calls of the index helpers into arithmetic at their call sites, in place:
    ti(a, f) -> ((a) +% (f)) & 8191u64      slot(i) -> ((i) & 127u64) *% 64u64
    sp(k) -> ((k) & 7u64)    sc(k) -> ((k) & 7u64) + 8u64    sb(k) -> ((k) & 7u64) + 16u64
    lm(i) -> ((i) & 127u64)  lm8(i) -> ((i) & 1023u64)
Why: Clever's C backend copies a whole local array before evaluating an index expression
that contains a call (the call might, in general, write the array), so `t[ti(b, f)]` on
the 64 KiB record table costs a 64 KiB copy and 64 KiB of stack. With plain arithmetic in
the index there is no call and no copy. The helpers stay defined (for reading); only
their uses are rewritten.
    python3 -I tools/expand_index.py src/*.clvr"""
import re, sys

RULES = {
    "ti": lambda a: "(((%s) +%% (%s)) & 8191u64)" % (a[0], a[1]),
    "slot": lambda a: "(((%s) & 127u64) *%% 64u64)" % a[0],
    "sp": lambda a: "((%s) & 7u64)" % a[0],
    "sc": lambda a: "(((%s) & 7u64) + 8u64)" % a[0],
    "sb": lambda a: "(((%s) & 7u64) + 16u64)" % a[0],
    "lm": lambda a: "((%s) & 127u64)" % a[0],
    "lm8": lambda a: "((%s) & 1023u64)" % a[0],
}
NAME = re.compile(r"(?<![\w.])(ti|slot|sp|sc|sb|lm|lm8)\(")

def args(s, i):
    """s[i] is just after '('; returns (list of args, index after ')')"""
    depth, start, out = 0, i, []
    while i < len(s):
        c = s[i]
        if c in "([{": depth += 1
        elif c in ")]}":
            if depth == 0:
                out.append(s[start:i].strip()); return out, i + 1
            depth -= 1
        elif c == "," and depth == 0:
            out.append(s[start:i].strip()); start = i + 1
        i += 1
    raise ValueError("unbalanced")

def expand(s):
    while True:
        changed = False
        out, pos = [], 0
        for m in NAME.finditer(s):
            if m.start() < pos: continue
            line_start = s.rfind("\n", 0, m.start()) + 1
            if re.match(r"\s*(inline\s+)?(private\s+)?fun\s", s[line_start:m.start()] + " ") and "fun " in s[line_start:m.start()]:
                continue  # the definition
            a, end = args(s, m.end())
            out.append(s[pos:m.start()]); out.append(RULES[m.group(1)](a)); pos = end; changed = True
        out.append(s[pos:])
        s = "".join(out)
        if not changed: return s

for f in sys.argv[1:]:
    src = open(f).read()
    new = expand(src)
    if new != src:
        open(f, "w").write(new)
        print("expanded", f)
