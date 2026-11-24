"""The reference libraries against the model (tests/difftest.py --refs). Per library, each
case is: agree (both accept, same records), both reject, or a disagreement (both accept
with different records, or one accepts what the other rejects). Disagreements may be
upstream bugs: per docs/DESIGN.md §8 they are written only to the private security inbox
(~/.clever-security-inbox/clever-dns-refcmp/, mode 700), never to this repository, and
this prints only counts."""
import os
import struct
import subprocess
import sys
from collections import Counter

import model

INBOX = os.path.expanduser("~/.clever-security-inbox/clever-dns-refcmp")
NAMES = {"H": "hickory-proto", "L": "ldns", "K": "libknot"}


def compare(cases, want_lines, driver, seed):
    data = b"".join(struct.pack("<I", len(m)) + m for m in cases)
    p = subprocess.run([driver, "--refs"], input=data, capture_output=True, timeout=3600)
    if p.returncode not in (0, 3):
        sys.stderr.write(p.stderr.decode(errors="replace")[-3000:])
        # a crash of a reference library on some input is itself a finding: say so only
        raise SystemExit("driver-refs exited %d (see the inbox for the input)" % p.returncode)
    lines = p.stdout.decode(errors="replace").split("\n")
    per = len(lines) // max(1, len(cases))
    stats = {k: Counter() for k in NAMES}
    os.makedirs(INBOX, mode=0o700, exist_ok=True)
    os.chmod(os.path.dirname(INBOX), 0o700)
    os.chmod(INBOX, 0o700)
    dump = open(os.path.join(INBOX, "seed-%d.txt" % seed), "w")
    os.chmod(dump.name, 0o600)
    for i, m in enumerate(cases):
        mine = model.ref_form(m)
        block = lines[i * 4:i * 4 + 4]
        for ln in block[1:]:
            tag, _, rest = ln.partition(" ")
            if tag not in NAMES:
                continue
            ok = rest.startswith("ok")
            if mine is None and not ok:
                kind = "both-reject"
            elif mine is not None and ok:
                kind = "agree" if rest == mine else "differ"
            elif mine is None:
                kind = "ref-accepts"
            else:
                kind = "ref-rejects"
            stats[tag][kind] += 1
            if kind not in ("agree", "both-reject"):
                dump.write("%s %s case=%d msg=%s\n  model: %s\n  ref:   %s\n" % (NAMES[tag], kind, i, m.hex(), want_lines[i][:400], rest[:400]))
    dump.close()
    for tag, c in stats.items():
        dis = c["differ"] + c["ref-accepts"] + c["ref-rejects"]
        print("%s: %d agree, %d both reject, %d disagreements (written to the inbox)" % (NAMES[tag], c["agree"], c["both-reject"], dis))
