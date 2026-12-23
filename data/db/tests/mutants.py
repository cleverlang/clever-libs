#!/usr/bin/env python3
"""Do the suites notice bugs? Each mutant is one planted bug in a copy of src/; the unit tests,
the oracle or the crash torture must fail on every one.   python3 tests/mutants.py [NAME...]"""
import os, shutil, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CLEVER = os.environ.get("CLEVER_BIN", os.path.join(ROOT, "..", "cleverlang", ".lake/build/bin/clever"))
OUT = os.path.join(ROOT, "out", "mutants")

M = [
    ("reuse-checkpointed-pages", "pager.clvr", "minU(o, cg(c, C_CKPT_TXID))", "o"),
    ("reuse-snapshot-pages", "pager.clvr", "cg(c, b +% 4u64) < o", "false"),
    ("free-born-as-mem", "pager.clvr", "if (born > cg(c, C_CKPT_TXID)) { 0u64 } else { PT_DIRTY }", "0u64"),
    ("no-chain", "crc32c.clvr", "~crcUpdate(~seed.truncU32(), b, from, n)", "~crcUpdate(0xFFFF_FFFFu32, b, from, n)"),
    ("no-record-crc", "wal.clvr", "if (ld32(w, at) != crc32cSeeded(chain, w, at +% 4u64, size -% 4u64)) { return 0u64 }", ""),
    ("no-sync-before-meta", "db.clvr", "  if (syncDb(c, d) != 0u64) { return E_IO }\n  metaWrite(c, o)", "  metaWrite(c, o)"),
    ("no-sync-after-meta", "db.clvr", "  if (d.devWrite(h, slot << 12, o.sub(0u64, PAGE)) != PAGE) { return E_IO }\n  if (syncDb(c, d) != 0u64) { return E_IO }", "  if (d.devWrite(h, slot << 12, o.sub(0u64, PAGE)) != PAGE) { return E_IO }"),
    ("one-meta-slot", "db.clvr", "val slot = (cg(c, C_GEN) +% 1u64) & 1u64", "val slot = 1u64"),
    ("no-commit-sync", "db.clvr", "if (d.devSync(cg(c, C_WAL_H)) == 0u64) {\n        inc(c, C_STAT_SYNC)", "if (true) {\n        inc(c, C_STAT_SYNC)"),
    ("no-commit-flush", "db.clvr", "    r = walFlush(c, w, d)\n    if (r == 0u64 && cg(c, C_SYNC)", "    if (r == 0u64 && cg(c, C_SYNC)"),
    ("replay-keeps-open-txn", "db.clvr", "if (open) { txnAbort(c) }", "if (open) { txnPublish(c) }"),
    ("no-generation-in-log", "wal.clvr", "st64(w, 8u64, gen)", "st64(w, 8u64, 1u64)"),
    ("no-later-log-check", "db.clvr", "lg > gen) { return E_CORRUPT }", "false) { return E_CORRUPT }"),
    ("no-page-crc", "page.clvr", "if (ld32(m, p) != crc32cSeeded(pid, m, p +% 4u64, PAGE -% 4u64)) { return false }", ""),
    ("abort-keeps-records", "wal.clvr", "  cs(c, C_W_CRC, cg(c, C_T_CRC))\n", ""),
    ("no-shadow-copy", "btree.clvr", "    if (pTxid(m, at0(c, old)) != tx) {", "    if (false) {"),
    ("separator-is-left-key", "btree.clvr", "val len = minU(l +% 1u64, bn)", "val len = minU(l, bn)"),
    ("merge-loses-separator", "btree.clvr", "    removeCell(m, up, li)\n    setChild(m, up, li, cur)", "    removeCell(m, up, li)"),
    ("prefix-not-shrunk", "page.clvr", "if (l < plen) { rehead(m, p, l) }", ""),
    ("dirty-evicted-unwritten", "pager.clvr", "else if (e & PT_DIRTY != 0u64) {", "else if (false) {"),
    ("cursor-keeps-released-frame", "pager.clvr", "  inc(c, C_EPOCH)\n  val n = cg(c, C_NFREEFR)", "  val n = cg(c, C_NFREEFR)"),
    ("cursor-survives-snapshot-end", "mvcc.clvr", "  cs(c, b, 0u64)\n  inc(c, C_EPOCH)\n", "  cs(c, b, 0u64)\n"),
    ("cursor-keeps-old-leaf", "btree.clvr", "  cs(cur, CUR_LEAF, 0u64)\n  cs(cur, CUR_IDX +% lvl, i)\n", "  cs(cur, CUR_IDX +% lvl, i)\n"),
    ("cursor-survives-change", "pager.clvr", "  inc(c, C_MODSEQ)\n  inc(c, C_EPOCH)\n", "  inc(c, C_MODSEQ)\n"),
    ("finger-survives-delete", "btree.clvr", "  treeChanged(c)\n  cs(c, C_FINGER, 0u64)\n", "  treeChanged(c)\n"),
    ("finger-survives-begin", "mvcc.clvr", "  cs(c, C_FINGER, 0u64)\n  treeChanged(c)\n  logWords", "  treeChanged(c)\n  logWords"),
    ("frag-forgotten", "page.clvr", "else { setFrag(m, p, pFrag(m, p) +% size) }", ""),
    ("stop-at-equal-head", "page.clvr", "if (c0 == 2u64) { return base }", "return base"),
    ("free-scan-skips-root", "mvcc.clvr", "  cs(c, marks +% cg(c, C_ROOT), 1u64)\n", ""),
    ("unlink-never", "btree.clvr", "    lvl = unlinkPath(c, m, leafLvl, pids, pos)\n", ""),
    ("unlink-keeps-left-child", "btree.clvr", "    setLeft(m, p, childAt(m, p, 1u64))\n", ""),
    ("unlink-leaks-pages", "btree.clvr", "    if (k > u) { freePid(c, pids[k & 15u64], tx) }\n", ""),
    ("group-sync-forgotten", "db.clvr", "  if (d.devSync(cg(c, C_WAL_H)) != 0u64) {\n    cs(c, C_POISON, 1u64)\n    return E_IO\n  }\n  inc(c, C_STAT_SYNC)", "  inc(c, C_STAT_SYNC)"),
    ("no-truncate-after-recovery-ckpt", "db.clvr", "  ckptDone(c, w)\n", "  inc(c, C_GEN)\n  cs(c, C_CKPT_TXID, cg(c, C_TXID))\n"),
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
        for cmd in ([CLEVER, "c", f"{d}/src/host.clvr", "--caps=host", "-o", f"{d}/host.c"],
                    [CLEVER, "header", f"{d}/src/host.clvr", "--caps=host", "-o", f"{d}/host.h"],
                    ["clang", "-O2", "-w", "-c", f"{d}/host.c", "-o", f"{d}/host.o"]):
            r = sh(cmd)
            if r.returncode != 0:
                sys.exit(f"{name}: does not build: {r.stdout}{r.stderr}")
        shutil.copytree(os.path.join(ROOT, "tests", "unit"), os.path.join(d, "tests", "unit"))
        who = None
        r = sh([CLEVER, "c", f"{d}/tests/unit/main.clvr", "--exe", "-o", f"{d}/unit"])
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
