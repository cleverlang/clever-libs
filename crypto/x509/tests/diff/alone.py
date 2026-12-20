#!/usr/bin/env python3
"""The differential's alarm: cases clever-x509 accepts while OpenSSL, rustls-webpki and Go
all reject. Each must be listed (by id) in the accept-alone file with a reason; exit 1
on any that is not, printing them.
    python3 -I tests/diff/alone.py CASES.tsv GO.txt ACCEPT-ALONE.txt"""
import sys
rows = [l.rstrip("\n").split("\t") for l in open(sys.argv[1])]
go = [l.rstrip("\n") for l in open(sys.argv[2])]
listed = {l.split()[0] for l in open(sys.argv[3]) if l.strip() and not l.startswith("#")}
alone = [r for r, g in zip(rows, go) if r[3] == "0" and r[4] != "0" and r[6] != "0" and g != "OK"]
new = [r for r in alone if r[0] not in listed]
for r, in zip(new):
    print("ACCEPTED ALONE %s  (openssl: %s; webpki: %s)" % (r[0], r[5], r[7]))
print("%d cases accepted by clever-x509 alone, %d of them unlisted" % (len(alone), len(new)))
sys.exit(1 if new else 0)
