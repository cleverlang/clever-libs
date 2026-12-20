"""Reader for the repo's ACVP .vec files (blank-line separated key=value stanzas)."""
import os

VECTORS = os.environ.get("CLEVER_PQ_VECTORS") or os.path.normpath(
    os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "tests", "vectors"))


def load(relpath):
    """Returns the stanzas of tests/vectors/<relpath> as dicts, or None if it does not exist."""
    path = os.path.join(VECTORS, relpath)
    if not os.path.isfile(path):
        return None
    out, cur = [], {}
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.rstrip("\n")
            if line.startswith("#"):
                continue
            if not line.strip():
                if cur:
                    out.append(cur)
                    cur = {}
                continue
            k, _, v = line.partition("=")
            cur[k] = v
    if cur:
        out.append(cur)
    return out
