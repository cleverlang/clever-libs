#!/usr/bin/env python3
"""Report trap sites `clever checks` keeps in a package build, mapped to file:line."""
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CLEVER = [os.path.join(ROOT, "tools", "clever.sh")]


def main(argv):
    if len(argv) < 2:
        sys.stderr.write("usage: tools/sites.py FILE [--target c|wasm]\n")
        return 2
    src = argv[1]
    target = argv[argv.index("--target") + 1] if "--target" in argv else "c"
    env = dict(os.environ, CLEVER_TV=os.environ.get("CLEVER_TV", "strict"))
    ex = subprocess.run(CLEVER + ["expand", src], capture_output=True, text=True, env=env)
    if ex.returncode != 0:
        sys.stderr.write(ex.stdout + ex.stderr)
        return 2
    marks = [
        (i + 1, m.group(1))
        for i, line in enumerate(ex.stdout.split("\n"))
        if (m := re.match(r"// ---- clever (?:file|entry) .* path=(\S+) ----", line))
    ]

    def locate(lineno):
        f, start = src, 1
        for mline, path in marks:
            if mline <= lineno:
                f, start = path, mline
            else:
                break
        return f, lineno - start

    out = subprocess.run(CLEVER + ["checks", src, "--target", target], capture_output=True, text=True, env=env)
    text = out.stdout + out.stderr
    if out.returncode != 0 and not re.search(r"\S+:\d+:\d+\s+\S+\s+.*?\s+in \S+", text):
        sys.stderr.write(text)
        return 2
    seen = {}
    for line in text.split("\n"):
        m = re.match(r"\S+:(\d+):(\d+)\s+(\S+)\s+(.*?)\s+in (\S+)", line)
        if not m:
            continue
        lineno, col, kind, detail, fn = int(m.group(1)), int(m.group(2)), m.group(3), m.group(4), m.group(5)
        f, fline = locate(lineno)
        key = (f, fline, col, kind)
        if key not in seen:
            seen[key] = (detail, fn)
    for (f, fline, col, kind), (detail, fn) in sorted(seen.items()):
        print(f"{f}:{fline}:{col}  {kind}  {detail}  (in {fn})")
    print(f"total trap sites: {len(seen)}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
