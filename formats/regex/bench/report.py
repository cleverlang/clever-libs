#!/usr/bin/env python3
"""BENCHMARKS.md's tables from a bench/run.sh log.

    bench/report.py LOG [--vs EARLIER-LOG]

For every row and engine: the median over rounds of each round's best time. Ratios are
clever-regex's time over the other engine's, paired by round, their median (below 1:
clever-regex faster), with the number of rounds clever-regex was faster. A ratio within
5% of 1 is a tie. Rows where the engines' match counts or checksums disagree are flagged;
PCRE2 rows that hit its match limit are marked `limit` (no time is comparable then).
With --vs, a last table compares each row's time and ratio to Rust regex with an earlier
log's (a round-to-round comparison).
"""
import collections, statistics, sys


def load(path):
    """row -> engine -> [(round, best, median, count, sum, bytes, status)], header lines"""
    rows = collections.OrderedDict()
    header = []
    for line in open(path):
        if line.startswith("#"):
            header.append(line.rstrip())
            continue
        f = line.rstrip("\n").split("\t")
        if len(f) != 9:
            continue
        rnd, row, eng, cnt, sm, best, med, nbytes, status = f
        rows.setdefault(row, collections.OrderedDict()).setdefault(eng, []).append(
            (int(rnd), int(best), int(med), int(cnt), int(sm), int(nbytes), status))
    return rows, header


rows, header = load(sys.argv[1])
earlier = load(sys.argv[sys.argv.index("--vs") + 1])[0] if "--vs" in sys.argv else None


def fmt_time(ns):
    if ns >= 1e6:
        return f"{ns / 1e6:,.2f} ms"
    if ns >= 1e3:
        return f"{ns / 1e3:,.1f} us"
    return f"{ns:,.0f} ns"


def summary(samples):
    return statistics.median(s[1] for s in samples)


def paired(a, b):
    """median ratio a/b over rounds both ran, and rounds where a was faster"""
    bb = {s[0]: s[1] for s in b}
    rs = [s[1] / bb[s[0]] for s in a if s[0] in bb and bb[s[0]] > 0]
    if not rs:
        return None, 0, 0
    return statistics.median(rs), sum(1 for r in rs if r < 1), len(rs)


def verdict(r):
    if r is None:
        return ""
    if r < 0.95:
        return "win"
    if r <= 1.05:
        return "tie"
    return "loss"


def kind(row):
    """the row's kind prefix (bytes rows: literal/..., Unicode rows: u/literal/...)"""
    return row.split("/")[1] if row.startswith("u/") else row.split("/")[0]


def table(unicode):
  out = []
  out.append("| row | clever-regex | throughput | Rust regex | ratio (rounds won) | PCRE2 JIT | ratio | PCRE2 | ratio | counts |")
  out.append("|---|---:|---:|---:|---|---:|---|---:|---|---|")
  tally = collections.Counter()
  for row, engs in rows.items():
    c = engs.get("clever")
    if not c or row.startswith("u/") != unicode:
        continue
    ct = summary(c)
    nbytes = c[0][5]
    thr = f"{nbytes / ct * 1e3:,.0f} MB/s" if nbytes and ct and kind(row) != "compile" else ""
    cells = [row, fmt_time(ct), thr]
    counts = set()
    for eng in ("rust-regex", "pcre2-jit", "pcre2"):
        e = engs.get(eng)
        if not e:
            cells += ["", ""]
            continue
        if any(s[6] == "limit" for s in e):
            cells += [fmt_time(summary(e)), "match limit"]
            continue
        if any(s[6] == "error" for s in e):
            cells += ["error", ""]
            continue
        counts.add((e[0][3], e[0][4] if eng == "rust-regex" or kind(row) == "captures" else None))
        r, won, n = paired(c, e)
        v = verdict(r)
        if eng == "rust-regex":
            tally[v] += 1
        cells += [fmt_time(summary(e)), f"**{r:.2f}** ({won}/{n}, {v})" if r is not None else ""]
    rust = engs.get("rust-regex")
    agree = "agree" if not rust or (c[0][3] == rust[0][3] and (kind(row) != "captures" or c[0][4] == rust[0][4])) else "DIFFER"
    pj = engs.get("pcre2-jit")
    if pj and not any(s[6] != "ok" for s in pj) and pj[0][3] != c[0][3]:
        agree += " (PCRE2 count differs)"
    cells.append(f"{c[0][3]:,} {agree}")
    out.append("| " + " | ".join(cells) + " |")
  return out, tally


print("\n".join(h for h in header))
for unicode, title in ((False, "Bytes suite (regex::bytes, Unicode off; PCRE2 without UTF)"),
                       (True, "Unicode suite (regex::Regex, clever-regex flags 96; PCRE2 UTF | UCP)")):
    out, tally = table(unicode)
    if len(out) <= 2:
        continue
    print()
    print(f"### {title}")
    print()
    print("\n".join(out))
    print()
    print(f"Against Rust regex: {tally['win']} wins, {tally['tie']} ties, {tally['loss']} losses (ratio below 0.95, within 5%, above 1.05).")

# wasm: direct emitter vs LLVM route
wout = ["| row | clever wasm --direct | clever wasm (LLVM) | direct / LLVM | native C |", "|---|---:|---:|---|---:|"]
for row, engs in rows.items():
    d = engs.get("regex.direct.wasm")
    l = engs.get("regex.llvm.wasm")
    if not d or not l:
        continue
    r, won, n = paired(d, l)
    c = engs.get("clever")
    rr = f"**{r:.2f}** ({won}/{n})" if r is not None else ""
    wout.append(f"| {row} | {fmt_time(summary(d))} | {fmt_time(summary(l))} | {rr} | {fmt_time(summary(c)) if c else ''} |")
if len(wout) > 2:
    print()
    print("\n".join(wout))

# round to round: clever-regex's time and its ratio to Rust regex, earlier log vs this one
if earlier is not None:
    cout = ["| row | clever-regex before | now | ratio to Rust before | now |", "|---|---:|---:|---|---|"]
    moved = collections.Counter()
    for row, engs in rows.items():
        c, rust = engs.get("clever"), engs.get("rust-regex")
        e = earlier.get(row, {})
        c0, rust0 = e.get("clever"), e.get("rust-regex")
        if not c or not rust or not c0 or not rust0:
            continue
        r0, r1 = paired(c0, rust0)[0], paired(c, rust)[0]
        moved[(verdict(r0), verdict(r1))] += 1
        cout.append(f"| {row} | {fmt_time(summary(c0))} | {fmt_time(summary(c))} | **{r0:.2f}** ({verdict(r0)}) | **{r1:.2f}** ({verdict(r1)}) |")
    print()
    print("\n".join(cout))
    print()
    print("Verdicts before -> now: " + ", ".join(f"{a} -> {b}: {n}" for (a, b), n in sorted(moved.items())) + ".")
