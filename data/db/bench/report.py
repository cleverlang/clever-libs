#!/usr/bin/env python3
"""BENCHMARKS.md from the raw logs of one run:  report.py bench/results/NAME

For every tier, workload and opponent: the ratio opponent time / clever-db time of each round
(the two ran minutes apart at most, in the same round, in rotating order), and its median.
Fixed before the archived runs: a win is a median ratio of at least 1.03, a loss at most
0.97, anything between is a tie."""
import os
import re
import statistics as st
import sys

WIN, LOSS = 1.03, 0.97
TIERS = ["memory", "off", "normal", "full"]
ENGINES = ["clever-db", "sqlite", "redb", "lmdb"]
NAMES = {"sqlite": "SQLite 3", "redb": "redb", "lmdb": "LMDB", "clever-db": "clever-db"}
WORK = [
    ("seq-insert", "1. sequential insert, 100k, 1,000 per transaction"),
    ("rand-insert", "2. random insert, 100k, 1,000 per transaction"),
    ("point-lookup", "3. random point lookups, 100k, hot"),
    ("scan-1000", "4a. range scans of 1,000 records (100 of them)"),
    ("scan-10000", "4b. range scans of 10,000 records (20 of them)"),
    ("scan-1000-row", "4c. as 4a, clever-db's row cursor (one record per call)"),
    ("scan-10000-row", "4d. as 4b, clever-db's row cursor"),
    ("mixed-90-10", "5. mixed 90% read / 10% write, every write its own transaction"),
    ("commit-latency", "6. one-record transactions, commit latency"),
]
ABOUT = {
    "memory": "In memory: no file, no log. clever-db `mem_open`, SQLite `:memory:`, redb `InMemoryBackend` "
              "(commits with `Durability::None`). LMDB has no in-memory mode and is not in this tier.",
    "off": "On files, nothing synced. clever-db `SYNC_OFF` (the log is written at every commit), SQLite WAL with "
           "`synchronous=OFF`, redb `Durability::None`, LMDB `MDB_NOSYNC`.",
    "normal": "On files, consistent after a power loss, the last commits may be lost. clever-db `SYNC_NORMAL` and SQLite "
              "WAL with `synchronous=NORMAL` sync at checkpoints only; redb commits with `Durability::None`, LMDB with "
              "`MDB_NOSYNC`. Workloads 1, 2 and 5 end with one timed closing sync (clever-db checkpoint, SQLite "
              "`wal_checkpoint(FULL)`, redb `Immediate` commit, `mdb_env_sync`). **No engine syncs per commit in this "
              "tier** (audit below), so row 6 is the latency of an unsynced commit; the `full` tier has the synced one. "
              "LMDB with `MDB_NOSYNC` does not promise consistency after a power loss: its row in this tier is a "
              "weaker guarantee than the others'.",
    "full": "Every commit durable when it returns. clever-db `SYNC_FULL`, SQLite WAL with `synchronous=FULL` and "
            "`fullfsync=1`, redb `Durability::Immediate`, LMDB default. All four issue `F_FULLFSYNC` (audit below): one "
            "per commit, LMDB two (data and meta page). The mixed workload is not in this tier.",
}


def main():
    d = sys.argv[1]
    raw = {}
    heads = {}
    for t in TIERS:
        heads[t] = []
        for line in open(os.path.join(d, t + ".txt")):
            if line.startswith("#"):
                heads[t].append(line.rstrip())
            m = re.match(r"raw (\S+) (\d+) (\S+) (\S+) (\d+) (\d+) (\d+)$", line.strip())
            if m:
                raw[(m[1], m[3], m[4], int(m[2]))] = int(m[6]) / int(m[7])
    out = []
    p = out.append
    tally = {e: [0, 0, 0] for e in ENGINES[1:]}
    tt = {}
    body = []
    q = body.append
    losses, ties = [], []
    for t in TIERS:
        rounds = sorted({k[3] for k in raw if k[0] == t})
        q(f"## Tier `{t}`\n\n{ABOUT[t]} {len(rounds)} rounds.\n")
        q("Median ns per operation (record), then median paired ratio opponent / clever-db [min .. max over rounds].\n")
        eng = [e for e in ENGINES if any(k[0] == t and k[2] == e for k in raw)]
        q("| workload | clever-db | " + " | ".join(f"{NAMES[e]} | vs {NAMES[e]}" for e in eng[1:]) + " |")
        q("|---|--:|" + "--:|:--|" * (len(eng) - 1))
        for w, label in WORK:
            if not any(k[0] == t and k[1] == w for k in raw):
                continue
            mine = [raw[(t, w, "clever-db", r)] for r in rounds]
            row = [label, fmt(st.median(mine))]
            for e in eng[1:]:
                his = [raw[(t, w, e, r)] for r in rounds]
                ratios = [b / a for a, b in zip(mine, his)]
                med = st.median(ratios)
                v = "W" if med >= WIN else "L" if med <= LOSS else "T"
                k = "WTL".index(v)
                tally[e][k] += 1
                tt.setdefault(t, [0, 0, 0])[k] += 1
                wonr = sum(x > 1 for x in ratios)
                txt = f"{med:.2f}x [{min(ratios):.2f} .. {max(ratios):.2f}]"
                word = {"W": "win", "T": "tie", "L": "loss"}[v]
                row += [fmt(st.median(his)), f"**{word}** {txt}" if v != "W" else f"{word} {txt}"]
                line = f"`{t}` {label}: {NAMES[e]}, {med:.2f}x, ahead in {wonr} of {len(ratios)} rounds"
                if v == "L":
                    losses.append(line)
                if v == "T":
                    ties.append(line)
            q("| " + " | ".join(row) + " |")
        q("")
    tot = [sum(x[k] for x in tally.values()) for k in range(3)]
    p("# Benchmarks\n")
    p(f"Generated by `bench/report.py {d}` from the raw logs in `{d}/`; every measurement of the run is there and "
      "in the tables. Do not edit.\n")
    other = sorted(x for x in os.listdir(os.path.dirname(d.rstrip("/"))) if x != os.path.basename(d.rstrip("/")) and os.path.isdir(os.path.join(os.path.dirname(d.rstrip("/")), x)))
    if other:
        p("Also archived, not in these tables: " + ", ".join(f"`{x}`" for x in other) + " (see `bench/results/README.md`).\n")
    p(f"**Total: {tot[0]} wins, {tot[1]} ties, {tot[2]} losses** (one verdict per tier, workload and opponent).\n")
    p("| | wins | ties | losses |\n|---|--:|--:|--:|")
    for e in ENGINES[1:]:
        p(f"| vs {NAMES[e]} | {tally[e][0]} | {tally[e][1]} | {tally[e][2]} |")
    for t in TIERS:
        p(f"| tier `{t}` | {tt[t][0]} | {tt[t][1]} | {tt[t][2]} |")
    p("")
    p("**Losses:** " + ("none" if not losses else "") + "\n" + "\n".join(f"- {x}" for x in losses) + ("\n" if losses else ""))
    p("**Ties:** " + ("none" if not ties else "") + "\n" + "\n".join(f"- {x}" for x in ties) + ("\n" if ties else ""))
    p("## How\n")
    for line in open(os.path.join(d, "host.txt")):
        if not line.startswith("load before"):
            p(f"- {line.strip()}")
    for t in TIERS:
        up = [h.split("load averages:")[1].strip() for h in heads[t] if "load averages:" in h]
        p(f"- load averages (1, 5, 15 min) before and after tier `{t}`: {'; '.join(up)} (18 cores; other sessions on the host "
          "that do not take the lock are not excluded)")
    p("""- One thread, one process (`bench/rust`): clever-db, SQLite and LMDB are called through their C interfaces from
  Rust, redb natively. 16-byte keys (zero-padded decimal), 100-byte random values, 100,000 records. Keys and values
  are byte strings of any length to every engine (redb: `&[u8]`, not its fixed-width types).
- Every engine has a 256 MiB cache; clever-db and SQLite checkpoint at 4 MiB of log (SQLite's default). SQLite:
  `WITHOUT ROWID` table with a BLOB key, prepared statements, `locking_mode=EXCLUSIVE`, no mutexes. Inserts are upserts
  everywhere. clever-db's scans 4a and 4b use its batch cursor (`scan_batch`, up to 64 positions per call), 4c and 4d
  its row cursor; the others use the same row cursor in all four.
- The equal checkpoint threshold is in bytes of log, and the logs differ: clever-db logs the records (208 bytes
  for a one-record transaction here), SQLite whole pages. SQLite therefore checkpoints, and in `normal` and `full`
  syncs, far more often on small or random transactions. That is most of its gap in `normal` rows 2, 5 and 6.
- clever-db has one writer and one thread; the others pay for features it lacks
  (docs/DESIGN.md, "Limits").
- Alternating paired rounds: in a round every workload runs on every engine, in an order that rotates from round to
  round and is reversed in odd rounds. Before any time is reported, the contents are compared with the generator's
  (count, full scan, every lookup, every scan); a run with a wrong answer stops.
- Verdicts (the thresholds were set in `report.py` before the archived runs, after smoke runs of the harness
  whose numbers are not reported; the batch cursor was added after one of them showed LMDB ahead on scans): win at a median paired ratio of at least 1.03, loss at 0.97 or less,
  tie between. Timed under the host-wide lock (`tools/heavy.sh`).
""")
    for t in TIERS:
        for h in heads[t]:
            if t == "memory" and h.startswith("# LMDB"):
                continue
            if h.startswith(("# sqlite", "# redb", "# LMDB")):
                h = h.split(" compile_options:")[0] if t != "full" else h
                p(f"- tier `{t}`: {h[2:]}")
    p("")
    p("\n".join(body))
    p("## Which sync primitives each engine issues\n")
    p("Counted by interposing `fcntl`, `fsync`, `fdatasync` and `msync` (`bench/syncspy.c`), 20 one-record transactions, "
      "then the closing sync:\n\n```")
    p(open(os.path.join(d, "audit.txt")).read().rstrip())
    p("```\n")
    p("## Every round\n\nns per operation, in round order.\n")
    for t in TIERS:
        rounds = sorted({k[3] for k in raw if k[0] == t})
        p(f"### `{t}`\n\n```")
        for w, _ in WORK:
            for e in ENGINES:
                if (t, w, e, 0) in raw:
                    p(f"{w:16}{e:10}" + " ".join(f"{fmt(raw[(t, w, e, r)]):>9}" for r in rounds))
        p("```\n")
    print("\n".join(out))


def fmt(x):
    return f"{x:,.0f}" if x >= 1000 else f"{x:.0f}" if x >= 100 else f"{x:.1f}"


main()
