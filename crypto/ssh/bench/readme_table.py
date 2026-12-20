#!/usr/bin/env python3
"""The README's tally and short table, from the tables of bench/report.py: python3 -I bench/readme_table.py LOG"""
import os, re, subprocess, sys
t = subprocess.run([sys.executable, "-I", os.path.join(os.path.dirname(os.path.abspath(__file__)), "report.py"), sys.argv[1]], capture_output=True, text=True, check=True).stdout
sec, rows = None, {}
for l in t.split("\n"):
    if l.startswith("### "):
        sec = l[4:]
    m = [c.strip() for c in l.split("|")[1:-1]]
    if len(m) == 8 and m[0] not in ("Row", "---"):
        rows[(sec, m[0])] = m
tot = [l.split("|") for l in t.split("\n") if l.startswith("| total")][0]
each = [l.split("|") for l in t.split("\n") if re.match(r"\| (russh|OpenSSH) ", l)]
print(f"**{tot[2].strip()} wins, {tot[3].strip()} ties, {tot[4].strip()} losses** (" + "; ".join(f"{e[2].strip()}, {e[3].strip()}, {e[4].strip()} against {e[1].strip()}" for e in each) + ").")
print("\n| | clever-ssh | russh 0.65.4 | | OpenSSH 10.6p2 | |\n|---|---:|---:|---|---:|---|")
want = [("Key exch", "mlkem768x25519-sha256+ed25519", "mlkem768x25519-sha256 + Ed25519, both sides"), ("Key exch", "curve25519-sha256+ed25519", "curve25519-sha256 + Ed25519, both sides"),
        *[("chacha20-poly1305@openssh.com: seal + open", n, f"chacha20-poly1305 seal + open, {n} B") for n in ("64", "1024", "16384", "32768")],
        *[("aes128-gcm@openssh.com: seal + open", n, f"aes128-gcm seal + open, {n} B") for n in ("64", "1024", "16384")],
        ("Parsing", "kexinit+negotiate", "KEXINIT parse + negotiate"), ("Parsing", "channel-data-1024", "CHANNEL_DATA parse"), ("Parsing", "openssh-key-v1", "openssh-key-v1 parse")]
for s, n, label in want:
    m = next(v for (k, r), v in rows.items() if k.startswith(s) and r == n)
    c = lambda x: re.sub(r" \(.*\)", "", x)
    print(f"| {label} | {c(m[1])} | {c(m[2])} | {c(m[3])} {m[4].lower()} | {c(m[5])} | {c(m[6])} {m[7].lower()} |")
