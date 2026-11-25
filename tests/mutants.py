#!/usr/bin/env python3
"""Do the suites notice bugs? Each mutant is one planted bug in a copy of src/; the unit tests,
the oracle or the crash torture must fail on every one.   python3 tests/mutants.py [NAME...]"""
import os, shutil, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CLEVER = os.environ.get("CLEVER_BIN", os.path.join(ROOT, "..", "cleverlang", ".lake/build/bin/clever"))
OUT = os.path.join(ROOT, "out", "mutants")

M = [
    ("reuse-checkpointed-pages", "pager.clv", "minU(o, cg(c, C_CKPT_TXID))", "o"),
    ("reuse-snapshot-pages", "pager.clv", "cg(c, b +% 4u64) < o", "false"),
    ("free-born-as-mem", "pager.clv", "if (born > cg(c, C_CKPT_TXID)) { 0u64 } else { PT_DIRTY }", "0u64"),
    ("no-chain", "crc32c.clv", "~crcUpdate(~seed.truncU32(), b, from, n)", "~crcUpdate(0xFFFF_FFFFu32, b, from, n)"),
    ("no-record-crc", "wal.clv", "if (ld32(w, at) != crc32cSeeded(chain, w, at +% 4u64, size -% 4u64)) { return 0u64 }", ""),
    ("no-sync-before-meta", "db.clv", "  if (syncDb(c, d) != 0u64) { return E_IO }\n  metaWrite(c, o)", "  metaWrite(c, o)"),
    ("no-sync-after-meta", "db.clv", "  if (d.devWrite(h, slot << 12, o.sub(0u64, PAGE)) != PAGE) { return E_IO }\n  if (syncDb(c, d) != 0u64) { return E_IO }", "  if (d.devWrite(h, slot << 12, o.sub(0u64, PAGE)) != PAGE) { return E_IO }"),
    ("one-meta-slot", "db.clv", "val slot = (cg(c, C_GEN) +% 1u64) & 1u64", "val slot = 1u64"),
    ("no-commit-sync", "db.clv", "if (d.devSync(cg(c, C_WAL_H)) == 0u64) {\n        inc(c, C_STAT_SYNC)", "if (true) {\n        inc(c, C_STAT_SYNC)"),
    ("no-commit-flush", "db.clv", "    r = walFlush(c, w, d)\n    if (r == 0u64 && cg(c, C_SYNC)", "    if (r == 0u64 && cg(c, C_SYNC)"),
    ("replay-keeps-open-txn", "db.clv", "if (open) { txnAbort(c) }", "if (open) { txnPublish(c) }"),
    ("no-generation-in-log", "wal.clv", "st64(w, 8u64, gen)", "st64(w, 8u64, 1u64)"),
    ("no-later-log-check", "db.clv", "lg > gen) { return E_CORRUPT }", "false) { return E_CORRUPT }"),
    ("no-page-crc", "page.clv", "if (ld32(m, p) != crc32cSeeded(pid, m, p +% 4u64, PAGE -% 4u64)) { return false }", ""),
    ("abort-keeps-records", "wal.clv", "  cs(c, C_W_CRC, cg(c, C_T_CRC))\n", ""),
    ("no-shadow-copy", "btree.clv", "    if (pTxid(m, at0(c, old)) != tx) {", "    if (false) {"),
    ("separator-is-left-key", "btree.clv", "val len = minU(l +% 1u64, bn)", "val len = minU(l, bn)"),
    ("merge-loses-separator", "btree.clv", "    removeCell(m, up, li)\n    setChild(m, up, li, cur)", "    removeCell(m, up, li)"),
    ("prefix-not-shrunk", "page.clv", "if (l < plen) { rehead(m, p, l) }", ""),
    ("dirty-evicted-unwritten", "pager.clv", "else if (e & PT_DIRTY != 0u64) {", "else if (false) {"),
    ("finger-survives-delete", "btree.clv", "  inc(c, C_MODSEQ)\n  cs(c, C_FINGER, 0u64)\n", "  inc(c, C_MODSEQ)\n"),
    ("finger-survives-begin", "mvcc.clv", "  cs(c, C_FINGER, 0u64)\n  inc(c, C_MODSEQ)\n  logWords", "  inc(c, C_MODSEQ)\n  logWords"),
    ("frag-forgotten", "page.clv", "else { setFrag(m, p, pFrag(m, p) +% size) }", ""),
    ("stop-at-equal-head", "page.clv", "if (c0 == 2u64) { return base }", "return base"),
    ("free-scan-skips-root", "mvcc.clv", "  cs(c, marks +% cg(c, C_ROOT), 1u64)\n", ""),
    ("unlink-never", "btree.clv", "    lvl = unlinkPath(c, m, leafLvl, pids, pos)\n", ""),
    ("unlink-keeps-left-child", "btree.clv", "    setLeft(m, p, childAt(m, p, 1u64))\n", ""),
    ("unlink-leaks-pages", "btree.clv", "    if (k > u) { freePid(c, pids[k & 15u64], tx) }\n", ""),
    ("group-sync-forgotten", "db.clv", "  if (d.devSync(cg(c, C_WAL_H)) != 0u64) {\n    cs(c, C_POISON, 1u64)\n    return E_IO\n  }\n  inc(c, C_STAT_SYNC)", "  inc(c, C_STAT_SYNC)"),
    ("no-truncate-after-recovery-ckpt", "db.clv", "  ckptDone(c, w)\n", "  inc(c, C_GEN)\n  cs(c, C_CKPT_TXID, cg(c, C_TXID))\n"),
]


def sh(cmd, timeout=240):
    try:
        return subprocess.run(cmd, capture_output=True, text=True, timeout=timeout, cwd=ROOT)
    except subprocess.TimeoutExpired:
        return subprocess.CompletedProcess(cmd, 124, "", "timeout")


def main():
    only = set(sys.argv[1:])
    shutil.rmtree(OUT, ignore_errors=True)
    killed, alive = 0, []
    todo = [m for m in M if not only or m[0] in only]
    for name, f, old, new in todo:
        d = os.path.join(OUT, name)
        shutil.copytree(os.path.join(ROOT, "src"), os.path.join(d, "src"))
        p = os.path.join(d, "src", f)
        s = open(p).read()
        if old not in s:
            sys.exit(f"{name}: the text to mutate is not in {f}")
        open(p, "w").write(s.replace(old, new, 1))
        for cmd in ([CLEVER, "c", f"{d}/src/host.clv", "--caps=host", "-o", f"{d}/host.c"],
                    [CLEVER, "header", f"{d}/src/host.clv", "--caps=host", "-o", f"{d}/host.h"],
                    ["clang", "-O2", "-w", "-c", f"{d}/host.c", "-o", f"{d}/host.o"]):
            r = sh(cmd)
            if r.returncode != 0:
                sys.exit(f"{name}: does not build: {r.stdout}{r.stderr}")
        shutil.copytree(os.path.join(ROOT, "tests", "unit"), os.path.join(d, "tests", "unit"))
        who = None
        r = sh([CLEVER, "c", f"{d}/tests/unit/main.clv", "--exe", "-o", f"{d}/unit"])
        if r.returncode != 0:
            sys.exit(f"{name}: unit does not build: {r.stdout}{r.stderr}")
        r = sh([f"{d}/unit"])
        if r.returncode != 0:
            who = "unit: " + " ".join(r.stdout.split())
        for t, args in (("oracle", ["60000", "1"]), ("crash", ["1"]), ("crash", ["2"])):
            if who:
                break
            r = sh(["clang++", "-std=c++17", "-O2", "-w", "-I", d, f"tests/cpp/{t}.cpp", f"{d}/host.o", "-o", f"{d}/{t}"])
            if r.returncode != 0:
                sys.exit(r.stderr)
            r = sh([f"{d}/{t}"] + args)
            if r.returncode != 0:
                line = (r.stderr.strip().split("\n") or ["?"])[0][:110]
                who = f"{t}: {line or 'signal %d' % -r.returncode}"
                break
        if who:
            killed += 1
            print(f"killed  {name:34} {who}", flush=True)
        else:
            alive.append(name)
            print(f"ALIVE   {name}", flush=True)
    shutil.rmtree(OUT, ignore_errors=True)
    print(f"mutants: {killed} of {len(todo)} killed" + (f"; alive: {', '.join(alive)}" if alive else ""))
    sys.exit(1 if alive else 0)


main()
