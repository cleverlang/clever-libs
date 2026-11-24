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
NAMES = {"H": "hickory-proto", "L": "ldns", "K": "libknot", "C": "c-ares"}


# types whose RDATA holds names (libknot folds those names too)
NAME_TYPES = {2, 3, 4, 5, 6, 7, 8, 9, 12, 14, 15, 33, 39, 46, 47, 64, 65}


def fold_form(form):
    """the reference form with names' ASCII letters folded (owners; RDATA of NAME_TYPES)"""
    out = []
    for tok in form.split():
        if ":" not in tok or "," not in tok:
            out.append(tok)
            continue
        sec, rest = tok.split(":", 1)
        own, t, cl, ttl, rd = rest.split(",")
        own = model.fold(bytes.fromhex(own)).hex()
        if int(t) in NAME_TYPES:
            rd = model.fold(bytes.fromhex(rd)).hex()
        out.append("%s:%s,%s,%s,%s,%s" % (sec, own, t, cl, ttl, rd))
    return " ".join(out)


def bare_form(form):
    """the reference form without owners and RDATA (what c-ares's line has)"""
    out = []
    for tok in form.split():
        if ":" in tok and "," in tok:
            sec, rest = tok.split(":", 1)
            own, t, cl, ttl, rd = rest.split(",")
            tok = "%s:,%s,%s,%s," % (sec, t, cl, ttl)
        out.append(tok)
    return " ".join(out)


def run(driver, cases):
    data = b"".join(struct.pack("<I", len(m)) + m for m in cases)
    return subprocess.run([driver, "--refs"], input=data, capture_output=True, timeout=3600)


def find_crash(driver, cases):
    """the index of a case on which the driver dies (bisection)"""
    lo, hi = 0, len(cases)
    while hi - lo > 1:
        mid = (lo + hi) // 2
        if run(driver, cases[lo:mid]).returncode not in (0, 3):
            hi = mid
        else:
            lo = mid
    return lo


def compare(cases, want_lines, driver, seed):
    os.makedirs(INBOX, mode=0o700, exist_ok=True)
    cases = list(cases)
    want_lines = list(want_lines)
    crashes = 0
    for _ in range(20):
        p = run(driver, cases)
        if p.returncode in (0, 3):
            break
        # a reference library died on some input: that input goes to the inbox (never
        # to this repository), and the run goes on without it
        i = find_crash(driver, cases)
        crashes += 1
        with open(os.path.join(INBOX, "crash-seed%d-%d.txt" % (seed, crashes)), "w") as f:
            os.chmod(f.name, 0o600)
            f.write("driver-refs exit %d on msg=%s\n%s\n" % (run(driver, [cases[i]]).returncode, cases[i].hex(),
                    run(driver, [cases[i]]).stderr.decode(errors="replace")[-6000:]))
        del cases[i]
        del want_lines[i]
    if crashes:
        print("reference crashes: %d (inputs written to the inbox)" % crashes)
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
        block = lines[i * 5:i * 5 + 5]
        for ln in block[1:]:
            tag, _, rest = ln.partition(" ")
            if tag not in NAMES:
                continue
            ok = rest.startswith("ok")
            if mine is None and not ok:
                kind = "both-reject"
            elif mine is not None and ok:
                # libknot stores names lowercased: its names compare case-insensitively
                same = rest == mine or (tag == "K" and fold_form(rest) == fold_form(mine)) or \
                    (tag == "C" and rest == bare_form(mine))
                kind = "agree" if same else "differ"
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
