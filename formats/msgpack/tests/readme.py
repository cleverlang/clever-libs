"""Every clever, c and toml block of README.md is a part of a file under examples/, which the
gate compiles and runs."""
import pathlib
import re
import sys

root = pathlib.Path(__file__).resolve().parent.parent
sources = [p.read_text() for p in sorted((root / "examples").rglob("*")) if p.suffix in (".clvr", ".c", ".toml")]
blocks = re.findall(r"^```(clever|c|toml)\n(.*?)^```$", (root / "README.md").read_text(), re.M | re.S)
for lang, body in blocks:
    if not any(body in s for s in sources):
        sys.exit(f"readme: a {lang} block is not in examples/:\n{body}")
print(f"readme: {len(blocks)} code blocks are from examples/")
