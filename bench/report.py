#!/usr/bin/env python3
"""The tables of BENCHMARKS.md from bench/run.sh's logs:

    python3 -I bench/report.py out/bench/native.txt out/bench/wasm.txt

Each row: the input, Clever's MB/s and time per call, then per reference its MB/s and the
median of the per-round time ratios reference / Clever (above 1: Clever faster), marked
win (above 1.05), loss (below 0.95) or tie. A summary counts them per reference. The
"memcpy" column of the chunked rows is the copy picohttpparser's in-place decoder needs
before each call (timed inside its column too): a yardstick, not counted.
"""
import re
import sys

LINE = re.compile(r"^(request head|response head|chunked body|hpack decode|hpack encode)\s+(\S+)\s+(.*?)MB/s \(clever ([\d.]+) ns/call\) \|(.*?)(\s+\(.*\))?$")


def verdict(r):
    return "win" if r > 1.05 else "loss" if r < 0.95 else "tie"


def main(argv):
    rows = {}
    tally = {}
    for line in open(argv[1]):
        m = LINE.match(line.rstrip("\n"))
        if not m:
            continue
        what, file, speeds, ns, ratios, extra = m.groups()
        sp = dict(zip(speeds.split()[0::2], map(float, speeds.split()[1::2])))
        rt = {k.split("/")[0]: float(v) for k, v in re.findall(r"(\S+/clever) ([\d.]+)", ratios)}
        rows.setdefault(what, []).append((file, sp, float(ns), rt, (extra or "").strip()))
    for what, rs in rows.items():
        refs = [k for k in rs[0][1] if k != "clever"]
        print(f"\n### {what}\n")
        head = "| input | Clever MB/s | ns per call | " + " | ".join(f"{r} MB/s | {r} time / Clever" for r in refs) + " |"
        print(head)
        print("|" + "---|" * (3 + 2 * len(refs)))
        for file, sp, ns, rt, extra in rs:
            cells = [f"`{file}` {extra}".strip(), f"{sp['clever']:.0f}", f"{ns:.1f}"]
            for r in refs:
                if r == "memcpy":
                    cells += [f"{sp[r]:.0f}", f"{rt[r]:.3f} (yardstick)"]
                    continue
                v = verdict(rt[r])
                tally.setdefault(r, {"win": 0, "tie": 0, "loss": 0})[v] += 1
                cells += [f"{sp[r]:.0f}", f"{rt[r]:.3f} {v}"]
            print("| " + " | ".join(cells) + " |")
    print("\n### summary (wins / ties / losses of Clever, a win or a loss is more than 5%)\n")
    print("| reference | wins | ties | losses |")
    print("|---|---|---|---|")
    for r, t in tally.items():
        print(f"| {r} | {t['win']} | {t['tie']} | {t['loss']} |")
    if len(argv) > 2:
        print("\n### WebAssembly: `clever wasm --direct` against the LLVM route (Node --no-maglev)\n")
        print("| workload | input | LLVM MB/s | direct MB/s | direct time / LLVM |")
        print("|---|---|---|---|---|")
        for line in open(argv[2]):
            m = re.match(r"^(.*?)\s{2,}(\S+)\s+llvm\s+(\d+) direct\s+(\d+) MB/s \| direct/llvm time ([\d.]+)", line.rstrip())
            if m:
                print(f"| {m.group(1).strip()} | `{m.group(2)}` | {m.group(3)} | {m.group(4)} | {m.group(5)} |")


if __name__ == "__main__":
    main(sys.argv)
