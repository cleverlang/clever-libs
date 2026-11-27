#!/usr/bin/env python3
"""Every `declassify` in the package's sources, by function."""
import os
import re
import sys


def main():
    root = sys.argv[1]
    rows = []
    for name in sorted(os.listdir(root)):
        if not name.endswith(".clvr"):
            continue
        fn = "(top level)"
        counts = {}
        for line in open(os.path.join(root, name)):
            code = line.split("//", 1)[0]
            m = re.match(r"\s*(?:private\s+)?(?:inline\s+)?(?:export\s+)?fun\s+(\w+)", code)
            if m:
                fn = m.group(1)
            n = len(re.findall(r"\bdeclassify\(", code))
            if n:
                counts[fn] = counts.get(fn, 0) + n
        for f, n in counts.items():
            rows.append(f"{name} {f} {n}")
    print("\n".join(rows))


if __name__ == "__main__":
    main()
