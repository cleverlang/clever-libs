#!/usr/bin/env python3
"""Joins tests/c/diff.c's lines with Go's (tests/diff/go) and reports:
  1. each implementation's agreement with the expected results (limbo's, when the case
     file has them), scored cases only;
  2. every case where clever-x509 and another implementation disagree, bucketed by
     (who accepts, the other's reason), with the case ids.
    python3 -I tests/diff/report.py out/diff/cases.tsv out/diff/go.txt [--expected] > out/diff/report.txt"""
import collections, re, sys

rows = [l.rstrip("\n").split("\t") for l in open(sys.argv[1])]
go = [l.rstrip("\n") for l in open(sys.argv[2])]
assert len(rows) == len(go), (len(rows), len(go))
scored = "--expected" in sys.argv
impls = ["clever", "openssl", "webpki", "go"]
right = collections.Counter(); total = 0
buckets = collections.defaultdict(list)
def norm(s):
    s = re.sub(r"\{[^}]*\}", "{..}", s)          # webpki error contexts
    s = re.sub(r"0x[0-9a-f]+|\d{3,}", "N", s)
    return s[:110]
for (cid, exp, skip, cerr, orc, oerr, wrc, werr), g in zip(rows, go):
    ok = {"clever": cerr == "0", "openssl": orc == "0", "webpki": wrc == "0", "go": g == "OK"}
    why = {"clever": "E%s" % cerr, "openssl": oerr, "webpki": werr, "go": g[4:]}
    if scored and skip == "0":
        total += 1
        for i in impls:
            right[i] += ok[i] == (exp == "1")
    for other in impls[1:]:
        if ok["clever"] != ok[other]:
            if ok["clever"]:
                key = (other, "clever accepts, %s rejects: %s" % (other, norm(why[other])))
            else:
                key = (other, "%s accepts, clever rejects: %s" % (other, why["clever"]))
            buckets[key].append(cid)
if scored:
    print("agreement with the expected results (%d scored cases)" % total)
    for i in impls:
        print("  %-8s %5d  (%.2f%%)" % (i, right[i], 100.0 * right[i] / max(total, 1)))
    print()
print("disagreements with clever-x509, bucketed")
for other in impls[1:]:
    keys = sorted((k for k in buckets if k[0] == other), key=lambda k: -len(buckets[k]))
    print("\n== %s: %d cases" % (other, sum(len(buckets[k]) for k in keys)))
    for k in keys:
        ids = buckets[k]
        print("  %5d  %s" % (len(ids), k[1]))
        print("         e.g. %s" % ", ".join(ids[:4]))
