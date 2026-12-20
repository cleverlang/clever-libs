#!/usr/bin/env python3
"""Render the benchmark charts in docs/charts/ from the raw logs in bench/results/.

Every number drawn is parsed from a result file; nothing is hardcoded. Charts are HTML + CSS in the
cleverlang.org dark style (Sora, the Clever gradient), shot at 2x by headless Chrome into PNGs:

    docs/charts/slhdsa-zen5.png   SLH-DSA-SHA2-128s, AMD EPYC Zen 5, library to library vs OpenSSL
    docs/charts/slhdsa-m5.png     SLH-DSA-SHA2-128s, Apple M5 Max, library to library vs OpenSSL
    docs/charts/mlkem-mldsa.png   ML-KEM and ML-DSA geomean speedup vs OpenSSL, per library

    python3 tools/gen_charts.py          # write docs/charts/*.png and print the figures quoted in the docs
    python3 tools/gen_charts.py --md     # also print the markdown tables used in BENCHMARKS.md

Needs Google Chrome and the fonts of the sibling cleverlang-site checkout (../cleverlang-site/assets).
"""

from __future__ import annotations

import json
import math
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RES = ROOT / "bench" / "results"
OUT = ROOT / "docs" / "charts"

SLH_SETS = [
    "SHA2-128s", "SHA2-128f", "SHA2-192s", "SHA2-192f", "SHA2-256s", "SHA2-256f",
    "SHAKE-128s", "SHAKE-128f", "SHAKE-192s", "SHAKE-192f", "SHAKE-256s", "SHAKE-256f",
]
OPS = ["KeyGen", "Sign", "Verify"]


def geomean(xs):
    xs = list(xs)
    return math.exp(sum(math.log(x) for x in xs) / len(xs))


# --------------------------------------------------------------------------- parsers

_NATIVE_SLH = re.compile(
    r"^(SHA2|SHAKE)-(\d+[sf]) (KeyGen|Sign|Verify)\s+\d+ \|\s+([\d.]+) us \|\s+([\d.]+) us\s+([\d.]+)x p\s+[\d.]+x \|"
    r"(?:\s+([\d.]+) us\s+[\d.]+x p\s+[\d.]+x \|)?"
)


def _checked(printed, computed, ctx, tol=0.03):
    """Use the ratio the log prints; sanity-check it against the medians it sits next to."""
    assert abs(printed - computed) <= tol * computed + 0.006, (printed, computed, ctx)
    return printed


def parse_slh_native(path: Path) -> dict[str, list[dict]]:
    """Clever vs fastslhdsa 12-set logs. Returns {section_name: rows}. Sections split on '=== ... ==='."""
    sections: dict[str, list[dict]] = {}
    name = "main"
    for line in path.read_text().splitlines():
        m = re.match(r"^=== (.+?) ===", line)
        if m:
            name = m.group(1)
            continue
        m = _NATIVE_SLH.match(line)
        if m:
            fam, size, op, clever, fast, ratio, oneshot = m.groups()
            sections.setdefault(name, []).append({
                "set": f"{fam}-{size}", "op": op, "clever_us": float(clever), "fast_us": float(fast),
                "ratio": _checked(float(ratio), float(fast) / float(clever), line),
                "oneshot_us": float(oneshot) if oneshot else None,
            })
    for rows in sections.values():
        assert len(rows) == 36, (path, len(rows))
    return sections


def parse_slh_wasm(path: Path) -> list[dict]:
    rows = []
    for line in path.read_text().splitlines():
        m = re.match(r"^(sha2|shake)_(\d+[sf]) (KeyGen|Sign|Verify)\s+\d+\s+([\d.]+)\s+([\d.]+)\s+([\d.]+)\s+\S+\s+([\d.]+)x\s+([\d.]+)x\s*$", line)
        if m:
            fam, size, op, d, l, f, fd, fl = m.groups()
            d, l, f = float(d), float(l), float(f)
            rows.append({"set": f"{fam.upper()}-{size}", "op": op, "direct_us": d, "llvm_us": l, "fast_us": f,
                         "r_direct": _checked(float(fd), f / d, line, 0.05), "r_llvm": _checked(float(fl), f / l, line, 0.05)})
    assert len(rows) == 36, len(rows)
    return rows


_PAR_COLS = ("set T L clever_bytes clever_init_ms clever_first_ms clever_median_ms clever_min_ms clever_p95_ms "
             "fast_bytes fast_init_ms fast_first_ms fast_median_ms fast_min_ms fast_p95_ms ratio ci_low ci_high").split()


def _par_row(fields):
    r = dict(zip(_PAR_COLS, fields))
    for k in _PAR_COLS[1:]:
        r[k] = float(r[k]) if "." in r[k] else int(r[k])
    return r


def parse_slh_parallel(path: Path):
    """Current (uncommented) 144-config matrix + the independent 101-round 16T/L2 confirmation block."""
    lines = path.read_text().splitlines()
    current, confirm = [], []
    in_confirm = False
    for line in lines:
        if line.startswith("# Independent final-build confirmation"):
            in_confirm = True
            continue
        if in_confirm:
            if not line.strip():
                in_confirm = False
                continue
            f = line.lstrip("# ").split()
            if len(f) == len(_PAR_COLS) and re.match(r"^(sha2|shake)_", f[0]):
                confirm.append(_par_row(f))
            continue
        if line.startswith("#"):
            continue
        f = line.split()
        if len(f) == len(_PAR_COLS) and re.match(r"^(sha2|shake)_", f[0]):
            current.append(_par_row(f))
    assert len(current) == 144, len(current)
    for r in current + confirm:
        r["cls"] = "W" if r["ci_low"] > 1 else ("L" if r["ci_high"] < 1 else "P")
    return current, confirm


def _lib_name(header: str) -> str:
    h = header.strip()
    m = re.match(r"^(OpenSSL [\d.]+)", h)
    return m.group(1) if m else h


def parse_native(path: Path) -> list[dict]:
    """ML-KEM / ML-DSA logs. Drops the 'Baseline' column and trailing paired-baseline note."""
    rows, header = [], None
    for line in path.read_text().splitlines():
        if line.startswith("Operation"):
            header = [c.strip() for c in line.split("|")]
            continue
        m = re.match(r"^(ML-(?:KEM|DSA)-\d+) (KeyGen|Encaps|Decaps|Sign|Verify)\s*\|", line)
        if not m or header is None:
            continue
        cells = [c.strip() for c in line.split("|")]
        row = {"alg": m.group(1), "op": m.group(2), "libs": {}, "ratio": {}}
        for name, cell in zip(header[1:], cells[1:]):
            v = re.match(r"^([\d.]+) us(?:\s*\(\s*([\d.]+)x\))?", cell)
            if not v:
                continue
            if name == "Clever":
                row["clever_us"] = float(v.group(1))
            elif name == "Baseline":
                continue
            else:
                row["libs"][_lib_name(name)] = float(v.group(1))
                row["ratio"][_lib_name(name)] = _checked(float(v.group(2)), float(v.group(1)) / row["clever_us"], line)
        rows.append(row)
    assert len(rows) == 15, (path, len(rows))
    return rows


def parse_wasm_pq(path: Path) -> list[dict]:
    rows = []
    for line in path.read_text().splitlines():
        m = re.match(r"^(ML-(?:KEM|DSA)-\d+) (\w+)\s*\|\s*([\d.]+) us \|\s*([\d.]+) us \| ([\d.]+)x", line)
        if m:
            d, l = float(m.group(3)), float(m.group(4))
            rows.append({"alg": m.group(1), "op": m.group(2), "direct_us": d, "llvm_us": l,
                         "r_dl": _checked(float(m.group(5)), d / l, line)})
    assert len(rows) == 15, len(rows)
    return rows


def load_compare(path: Path) -> dict:
    d = json.loads(path.read_text())
    d["by_key"] = {(r["id"], r["scenario"], r["threads"]): r for r in d["rows"]}
    return d


# --------------------------------------------------------------------------- data model

def load_all():
    D = {}
    D["m5"] = parse_slh_native(RES / "slhdsa-m5-w4-5r.txt")["main"]
    zen = parse_slh_native(RES / "slhdsa-zen5-w6-5r.txt")
    D["zen5_rev"] = zen["UNIFIED DIST REVERSED LINK ORDER (5 rounds, hardened)"]
    D["zen5_std"] = zen["UNIFIED DIST STANDARD LINK ORDER (5 rounds, hardened)"]
    D["wasm_slh"] = parse_slh_wasm(RES / "slhdsa-wasm-w4-5r.txt")
    D["par"], D["par_confirm"] = parse_slh_parallel(RES / "slhdsa-m5-parallel-w4.txt")
    D["nat_m5"] = parse_native(RES / "native-m5-15r.txt")
    D["nat_zen5"] = parse_native(RES / "native-zen5-15r.txt")
    D["wasm_pq"] = parse_wasm_pq(RES / "wasm-r3-11r.txt")
    D["cmp_m5"] = load_compare(RES / "slhdsa-compare-m5.json")
    D["cmp_zen5"] = load_compare(RES / "slhdsa-compare-zen5.json")
    D["unh"] = json.loads((RES / "slhdsa-unhardened-bench.json").read_text())
    return D


def slh_stats(rows, key="ratio"):
    rs = [r[key] for r in rows]
    wins = sum(x > 1 for x in rs)
    return {"geomean": geomean(rs), "min": min(rs), "max": max(rs), "wins": wins, "n": len(rs)}


LIB_ORDER = ["OpenSSL", "liboqs", "RustCrypto", "libcrux"]


def lib_key(name):
    for i, k in enumerate(LIB_ORDER):
        if name.startswith(k):
            return i
    return 99


def family(lib):
    """'RustCrypto 0.3.4' (ml-kem) and 'RustCrypto 0.1.2' (ml-dsa) are one project."""
    return "RustCrypto" if lib.startswith("RustCrypto") else lib


def native_geomeans(rows):
    """{lib: (geomean, n_ops)} over every op the library has."""
    acc: dict[str, list[float]] = {}
    for r in rows:
        for lib, x in r["ratio"].items():
            acc.setdefault(family(lib), []).append(x)
    return {lib: (geomean(v), len(v)) for lib, v in sorted(acc.items(), key=lambda kv: lib_key(kv[0]))}


def native_set_geomeans(rows):
    """{alg: {lib: geomean}}, plus clever latencies per alg."""
    out, lat = {}, {}
    for r in rows:
        out.setdefault(r["alg"], {})
        lat.setdefault(r["alg"], []).append((r["op"], r["clever_us"]))
        for lib, x in r["ratio"].items():
            out[r["alg"]].setdefault(family(lib), []).append(x)
    return {a: {l: geomean(v) for l, v in sorted(d.items(), key=lambda kv: lib_key(kv[0]))} for a, d in out.items()}, lat


def overview(D):
    s = {
        "slh_m5": slh_stats(D["m5"]),
        "slh_zen5": slh_stats(D["zen5_rev"]),
        "slh_zen5_std": slh_stats(D["zen5_std"]),
        "slh_wasm_direct": slh_stats(D["wasm_slh"], "r_direct"),
        "slh_wasm_llvm": slh_stats(D["wasm_slh"], "r_llvm"),
        "pq_m5": native_geomeans(D["nat_m5"]),
        "pq_zen5": native_geomeans(D["nat_zen5"]),
    }
    return s


# --------------------------------------------------------------------------- formatting

def fmt_x(r):
    return f"{r:.2f}×"


def fmt_time_ms(ms):
    if ms < 1:
        us = ms * 1000
        return f"{us:.1f} µs" if us < 100 else f"{us:.0f} µs"
    return f"{ms:.2f} ms" if ms < 100 else f"{ms:.1f} ms"


def fmt_us(us):
    if us >= 1_000_000:
        return f"{us / 1e6:.2f} s"
    if us >= 1000:
        ms = us / 1000
        return f"{ms:.2f} ms" if ms < 100 else f"{ms:.1f} ms"
    return f"{us:.1f} µs" if us < 100 else f"{us:.0f} µs"


def nice_step(maxv, target=6):
    raw = maxv / target
    mag = 10 ** math.floor(math.log10(raw))
    for m in (1, 2, 2.5, 5, 10):
        if m * mag >= raw:
            return m * mag
    return 10 * mag


# --------------------------------------------------------------------------- the cleverlang.org look
#
# Dark charts in the house style of cleverlang.org/evm and /pq: warm obsidian, a glass card, Sora headings,
# JetBrains Mono numbers, pill bars in dark tracks. Colours carry one meaning each, library to library:
#   clever-pq (fault-hardened)        the Clever gradient (--evm), with a soft glow
#   clever-pq, no self-checks         Clever amber, striped: benchmark-only, never a public signing path
#   fastslhdsa (fault-hardened)       green
#   OpenSSL (the 1.00× baseline)      light neutral
#   everything else                   muted neutral glass (fastslhdsa's no-self-checks build included)

SITE_FONTS = ROOT.parent / "cleverlang-site" / "assets"
FONTS = {  # family -> woff2 (the site's own files; Sora is the Clever face)
    "Sora": SITE_FONTS / "v4" / "fonts" / "sora.woff2",
    "JetBrains Mono": SITE_FONTS / "v3" / "fonts" / "jetbrains-mono.woff2",
    "Geist Mono": SITE_FONTS / "v3" / "fonts" / "geist-mono.woff2",
}
CHROME = "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome"
WIDTH = 920  # logical px; rendered at deviceScaleFactor 2 -> 1840 px

EVM = "linear-gradient(96deg, #ffc531 0%, #ff7a1f 34%, #ff3d1f 62%, #ff4fa0 100%)"
COLORS = {
    "me": EVM,
    "test": "repeating-linear-gradient(135deg, #ffc531 0 6px, rgba(255,197,49,0.62) 6px 10px)",
    "fsl": "#2bd47d",
    "base": "rgba(250,246,239,0.52)",
    "them": "rgba(250,246,239,0.22)",
}


def font_faces():
    import base64
    out = []
    for fam, p in FONTS.items():
        b64 = base64.b64encode(p.read_bytes()).decode()
        out.append(f'@font-face{{font-family:"{fam}";src:url(data:font/woff2;base64,{b64}) format("woff2");font-weight:100 900;}}')
    return "\n".join(out)


CSS = """
*{box-sizing:border-box;margin:0;padding:0}
html,body{background:transparent;width:%(W)dpx}
body{font-family:"Sora",sans-serif;color:#faf6ef;-webkit-font-smoothing:antialiased}
.card{position:relative;overflow:hidden;width:%(W)dpx;border-radius:22px;padding:26px 28px 22px;
  background:linear-gradient(152deg,rgba(255,255,255,0.06) 0%%,rgba(255,255,255,0) 28%%),
             linear-gradient(140deg,rgba(58,40,28,0.38),rgba(10,8,7,0.92) 62%%),#0a0807;
  box-shadow:inset 0 1px 0 rgba(255,255,255,0.22),inset 0 0 0 1px rgba(255,255,255,0.11)}
.glow{position:absolute;pointer-events:none;width:560px;height:420px;right:-200px;top:-230px;border-radius:50%%;
  background:radial-gradient(closest-side,rgba(255,61,31,0.26),rgba(255,122,31,0.10) 55%%,transparent)}
.glow.b{left:-260px;right:auto;top:auto;bottom:-300px;background:radial-gradient(closest-side,rgba(255,79,160,0.10),transparent)}
.kick{font:600 10.5px/1 "Geist Mono",monospace;letter-spacing:.14em;text-transform:uppercase;color:rgba(250,246,239,0.5)}
.kick b{font-weight:600;-webkit-text-fill-color:transparent;background:%(EVM)s;-webkit-background-clip:text;background-clip:text}
h1{margin-top:10px;font:700 22px/1.15 "Sora";letter-spacing:-.025em}
.sub{margin-top:6px;font:500 11.5px/1.4 "Geist Mono",monospace;color:rgba(250,246,239,0.56)}
.key{display:flex;flex-wrap:wrap;gap:6px 16px;margin-top:14px;font:500 11px/1 "Geist Mono",monospace;color:rgba(250,246,239,0.66)}
.key span{display:inline-flex;align-items:center;gap:7px;white-space:nowrap}
.key i{display:inline-block;width:18px;height:8px;border-radius:99px}
.grid{display:grid;gap:16px;margin-top:18px}
.cols2{grid-template-columns:1fr 1fr;align-items:start}
.stack{display:flex;flex-direction:column;gap:16px}
.panel{position:relative;padding:14px 16px 12px;border-radius:16px;background:rgba(255,255,255,0.025);
  box-shadow:inset 0 1px 0 rgba(255,255,255,0.07),inset 0 0 0 1px rgba(255,255,255,0.06)}
.ph{display:flex;justify-content:space-between;align-items:baseline;gap:10px;margin-bottom:10px}
.ph h2{font:650 13.5px/1.2 "Sora";letter-spacing:-.01em;white-space:nowrap}
.ph small{font:500 10px/1.2 "Geist Mono",monospace;color:rgba(250,246,239,0.46);white-space:nowrap}
.rows{position:relative}
.row{display:grid;grid-template-columns:var(--lw) 1fr 50px;align-items:center;column-gap:10px;height:var(--rh)}
.n{min-width:0;overflow:hidden;white-space:nowrap;line-height:1.1}
.n b{display:block;font:600 12px/1.15 "Sora";letter-spacing:-.01em;color:rgba(250,246,239,0.66);overflow:hidden;text-overflow:clip}
.n em{display:block;font:500 9.5px/1.15 "Geist Mono",monospace;font-style:normal;color:rgba(250,246,239,0.42);margin-top:1px}
.row.me .n b{font-weight:700;-webkit-text-fill-color:transparent;background:%(EVM)s;-webkit-background-clip:text;background-clip:text}
.row.me .n em{color:rgba(250,246,239,0.72)}
.row.test .n b,.row.fsl .n b,.row.base .n b{color:#faf6ef}
.row.test .n em{color:rgba(255,197,49,0.85)}
.t{position:relative;height:12px;border-radius:99px;background:rgba(255,255,255,0.07)}
.t i{position:absolute;left:0;top:0;bottom:0;border-radius:99px;min-width:4px}
.row.me .t i{box-shadow:0 0 18px rgba(255,61,31,0.42)}
.x{font:500 11.5px/1 "JetBrains Mono",monospace;font-variant-numeric:tabular-nums;text-align:right;color:rgba(250,246,239,0.6);white-space:nowrap}
.row.me .x{color:#fff;font-weight:700}
.row.test .x,.row.fsl .x,.row.base .x{color:rgba(250,246,239,0.86)}
.ref{position:absolute;top:-4px;bottom:-4px;width:0;border-left:1.5px dashed rgba(250,246,239,0.5);pointer-events:none}
.axis{position:relative;height:30px;margin-top:4px}
.axis span{position:absolute;top:3px;transform:translateX(-50%%);font:500 9.5px/1 "JetBrains Mono",monospace;color:rgba(250,246,239,0.36);white-space:nowrap}
.axis span.one{top:17px;color:rgba(250,246,239,0.74);font-weight:600}
.warn{padding:11px 14px;border-radius:12px;background:rgba(255,197,49,0.07);
  box-shadow:inset 0 0 0 1px rgba(255,197,49,0.42);font:500 11px/1.5 "Sora";color:rgba(250,246,239,0.78)}
.warn b{color:#ffc531;font-weight:700}
.warn strong{color:#faf6ef;font-weight:650}
.foot{margin-top:12px;font:500 9.5px/1.5 "Geist Mono",monospace;color:rgba(250,246,239,0.42)}
"""


def esc(s):
    from html import escape as _e
    return _e(str(s), quote=True)


def bar_panel(title, note, lanes, lw=128, rh=31, vmax=None):
    """One panel of library lanes. lanes: [(kind, name, sub, speed)] fastest first; speed vs OpenSSL (1.00x)."""
    top = max(v for *_, v in lanes)
    step = nice_step(top, 4)
    vmax = vmax or math.ceil(top / step - 1e-9) * step
    pct = lambda v: f"{100 * v / vmax:.4f}%"
    rows = []
    for kind, name, sub, v in lanes:
        rows.append(
            f'<div class="row {kind}" style="height:{rh if sub else rh - 7}px"><div class="n chk"><b>{esc(name)}</b>{f"<em>{esc(sub)}</em>" if sub else ""}</div>'
            f'<div class="t"><i style="width:{pct(v)};background:{COLORS[kind]}"></i></div>'
            f'<div class="x chk">{fmt_speed(v)}</div></div>')
    ticks = []
    t = 0.0
    while t <= vmax + 1e-9:
        if abs(t - 1) > 1e-9:
            ticks.append(f'<span style="left:{pct(t)}">{t:g}×</span>')
        t = round(t + step, 6)
    ticks.append(f'<span class="one" style="left:{pct(1)}">1× OpenSSL</span>')  # its own line, below the ticks
    # The reference line and axis live in the bar column: same grid as the rows.
    overlay = (f'<div style="position:absolute;inset:0;display:grid;grid-template-columns:var(--lw) 1fr 50px;column-gap:10px;pointer-events:none">'
               f'<div></div><div style="position:relative"><div class="ref" style="left:{pct(1)}"></div></div><div></div></div>')
    axis = (f'<div style="display:grid;grid-template-columns:var(--lw) 1fr 50px;column-gap:10px">'
            f'<div></div><div class="axis">{"".join(ticks)}</div><div></div></div>')
    return (f'<section class="panel" style="--lw:{lw}px;--rh:{rh}px"><div class="ph"><h2>{esc(title)}</h2><small>{esc(note)}</small></div>'
            f'<div class="rows">{"".join(rows)}{overlay}</div>{axis}</section>')


def page(kicker, title, sub, key, body, foot):
    keyhtml = "".join(f'<span><i style="background:{COLORS[k]}{";box-shadow:0 0 10px rgba(255,61,31,0.45)" if k == "me" else ""}"></i>{esc(l)}</span>' for k, l in key)
    return f"""<!doctype html><html><head><meta charset="utf-8"><style>{font_faces()}
{CSS % {"W": WIDTH, "EVM": EVM}}</style></head><body>
<div class="card" id="card"><div class="glow"></div><div class="glow b"></div><div style="position:relative">
<div class="kick"><b>clever-pq</b> · {esc(kicker)}</div><h1>{esc(title)}</h1><div class="sub">{esc(sub)}</div>
<div class="key">{keyhtml}</div>{body}<div class="foot">{foot}</div></div></div>
<script>
document.fonts.ready.then(() => {{
  const card = document.getElementById('card').getBoundingClientRect();
  const fams = [...document.fonts].filter(f => f.status === 'loaded').map(f => f.family.replace(/"/g, ''));
  const bad = [];
  for (const el of document.querySelectorAll('.chk, .chk *, h1, h2, .sub, .key span, .ph small, .axis span, .warn, .foot')) {{
    const r = el.getBoundingClientRect();
    if (el.scrollWidth > el.clientWidth + 1 && getComputedStyle(el).display !== 'inline') bad.push('overflow:' + el.textContent.trim().slice(0, 40));
    if (r.left < card.left + 4 || r.right > card.right - 4 || r.bottom > card.bottom - 4) bad.push('outside:' + el.textContent.trim().slice(0, 40));
  }}
  // label/value text must not collide with its neighbours in the same panel header
  for (const ph of document.querySelectorAll('.ph')) {{
    const [a, b] = [ph.children[0].getBoundingClientRect(), ph.children[1].getBoundingClientRect()];
    if (a.right > b.left - 4) bad.push('header-collision:' + ph.textContent.slice(0, 40));
  }}
  // axis labels must not collide with each other (per line)
  for (const ax of document.querySelectorAll('.axis')) {{
    const rs = [...ax.children].map(e => [e.getBoundingClientRect(), e.textContent]).sort((a, b) => a[0].left - b[0].left);
    for (let i = 1; i < rs.length; i++) for (let j = 0; j < i; j++)
      if (Math.abs(rs[i][0].top - rs[j][0].top) < 4 && rs[j][0].right > rs[i][0].left - 3) bad.push('axis-collision:' + rs[j][1] + '/' + rs[i][1]);
  }}
  // lane labels must stay inside their row
  for (const row of document.querySelectorAll('.row')) {{
    const r = row.getBoundingClientRect(), n = row.querySelector('.n').getBoundingClientRect();
    if (n.top < r.top - 0.5 || n.bottom > r.bottom + 0.5) bad.push('row-overflow:' + row.textContent.slice(0, 30));
  }}
  document.body.setAttribute('data-h', Math.ceil(card.height));
  document.body.setAttribute('data-fonts', [...new Set(fams)].sort().join(','));
  document.body.setAttribute('data-bad', JSON.stringify(bad));
}});
</script></body></html>"""


def _png_size(path: Path):
    import struct
    b = path.read_bytes()[:24]
    assert b[:8] == b"\x89PNG\r\n\x1a\n", path
    return struct.unpack(">II", b[16:24])


def render(html: str, out: Path):
    """HTML -> 2x PNG with headless Chrome: one pass to measure (and check fonts / overflow), one to shoot."""
    import subprocess
    import tempfile
    with tempfile.TemporaryDirectory(prefix="clever-pq-charts-") as td:
        src = Path(td) / (out.stem + ".html")
        src.write_text(html)
        common = [CHROME, "--headless=new", "--disable-gpu", "--hide-scrollbars", "--no-first-run", "--no-default-browser-check",
                  f"--user-data-dir={td}/profile", "--virtual-time-budget=4000", "--force-device-scale-factor=2"]
        dom = subprocess.run(common + [f"--window-size={WIDTH},3000", "--dump-dom", src.as_uri()],
                             capture_output=True, text=True, check=True).stdout
        m = re.search(r'<body data-h="(\d+)" data-fonts="([^"]*)" data-bad="([^"]*)"', dom)
        assert m, "chart page never reported its size (fonts.ready did not resolve?)"
        h, fonts, bad = int(m.group(1)), m.group(2).split(","), json.loads(m.group(3).replace("&quot;", '"'))
        assert {"Sora", "JetBrains Mono", "Geist Mono"} <= set(fonts), f"{out.name}: fonts not loaded: {fonts}"
        assert not bad, f"{out.name}: layout problems: {bad}"
        subprocess.run(common + [f"--window-size={WIDTH},{h}", "--default-background-color=00000000",
                                 f"--screenshot={out}", src.as_uri()], capture_output=True, check=True)
    assert _png_size(out) == (2 * WIDTH, 2 * h), (out, _png_size(out), h)
    return h


# --------------------------------------------------------------------------- SLH-DSA-SHA2-128s: library to library

CHART_NAME = {"rustcrypto": "RustCrypto", "fluhrer": "Fluhrer", "sphincsplus-sha2-avx2": "SPHINCS+ avx2 †",
              "sphincsplus-ref": "SPHINCS+ ref †", "pqclean-clean": "PQClean clean †", "pqclean-avx2": "PQClean avx2 †"}
CONFIG = {"-signer": "Signer", "-cached": "tree cache", "-parallel": "parallel", "-parallel-cached": "parallel · cache",
          "-multithread": "multithread", "-unhardened-signer": "Signer", "-signer-no-self-checks": "Signer"}


def slh_kind(rid):
    if rid.startswith("clever-pq"):
        return "test" if "no-self-checks" in rid else "me"
    if rid == "fastslhdsa" or rid == "fastslhdsa-signer":
        return "fsl"
    return "base" if rid == BASELINE_ID else "them"


def slh_lanes(sp, add_openssl_1t=False):
    """Collapse configurations to one lane per library (its fastest), keeping no-self-checks builds as their own lanes."""
    best = {}
    for r, v in sp:
        b = base_id(r["id"])
        key = (b, is_bench_only(r))
        if key not in best or v > best[key][1]:
            best[key] = (r, v)
    lanes = []
    for (b, bench), (r, v) in best.items():
        name = CHART_NAME.get(b, SHORT.get(b, r["library"]))
        cfg = CONFIG.get(r["id"][len(b):], "")
        if b == "fluhrer":
            cfg = "parallel-sphincsplus"
        sub = " · ".join(x for x in (("no self-checks" if bench else ""), cfg) if x)
        lanes.append((slh_kind(r["id"]), name, sub, v))
    if add_openssl_1t:
        lanes.append(("base", "OpenSSL", "1 thread", 1.0))
    return sorted(lanes, key=lambda l: -l[3])


SLH_KEY = [("me", "clever-pq · fault-hardened"), ("test", "clever-pq, no self-checks · benchmark-only"),
           ("fsl", "fastslhdsa · fault-hardened"), ("base", "OpenSSL = 1.00×"), ("them", "other libraries · unhardened")]

WARNING = ("<b>⚠ Fault injection.</b> One bit-flip during unhardened SLH-DSA signing can leak secret-key material "
           "(grafting-trees attack). <strong>rust-pq, OpenSSL, RustCrypto, liboqs</strong>, every grey library here and the "
           "benchmark-only <strong>no self-checks</strong> builds skip per-signature fault checks: do not use them in hardware "
           "wallets, HSMs, validator/sequencer keys, firmware/code signers or long-lived production keys. "
           "<strong>clever-pq always signs fault-hardened.</strong>")


def chart_slh(cmp, unh, machine, short_machine, expect):
    panels = speed_panels(cmp, unh)
    # Every figure quoted in the docs is re-derived from the unrounded JSON medians; fail loudly on any drift.
    for (pi, rid), (want_base_ms, want_ms, want_label) in expect.items():
        _, sc, _, base, sp = panels[pi]
        r, v = next((r, v) for r, v in sp if r["id"] == rid)
        assert base["median_ms"] == want_base_ms and r["median_ms"] == want_ms, (machine, pi, rid, base["median_ms"], r["median_ms"])
        got = f"{fmt_speed(v)} · {fmt_time_ms(r['median_ms'])}"
        assert got == want_label, (machine, pi, rid, got, want_label)
    (t1, _, _, b1, s1), (_, _, mt, _, smt), (_, _, _, bv, sv), _ = panels
    l1, lmt, lv = slh_lanes(s1), slh_lanes(smt, add_openssl_1t=True), slh_lanes(sv)
    # The hardened clever-pq lane is its Signer: the figure the README quotes.
    me = lambda lanes: next(v for k, _, _, v in lanes if k == "me")
    assert abs(me(l1) - next(v for r, v in s1 if r["id"] == "clever-pq-signer")) < 1e-12
    assert abs(me(lmt) - next(v for r, v in smt if r["id"] == "clever-pq-signer")) < 1e-12
    meta = lambda base: f"1.00× = OpenSSL · {fmt_time_ms(base['median_ms'])}"
    left = ('<div class="stack">' + bar_panel("Sign · 1 thread", meta(b1), l1, lw=150)
            + f'<div class="warn">{WARNING}</div></div>')
    right = ('<div class="stack">'
             + bar_panel(f"Sign · {mt} threads", f"vs OpenSSL 1 thread · {fmt_time_ms(b1['median_ms'])}", lmt, lw=150)
             + bar_panel("Verify · 1 thread", meta(bv), lv, lw=150) + "</div>")
    others = len(competitors(cmp))
    foot = ("Speed = OpenSSL median ÷ library median, longer bar = faster. One lane per library at its fastest configuration "
            "(<em>Signer</em> = cached multi-message signer). No-self-checks rows: benchmark-only builds from a separate interleaved run. "
            "† SPHINCS+ round 3.1 code. "
            + (f"conduition multithread spawns its own threads with no limit (up to {cmp['logical_cpus']} logical CPUs). "
               if any(r["id"] == "conduition-multithread" and r["threads"] > 8 for r in cmp["rows"]) else "")
            + "Full tables: BENCHMARKS.md · interactive: cleverlang.org/pq")
    html = page(f"SLH-DSA · {short_machine}", f"SLH-DSA-SHA2-128s on {machine}",
                f"clever-pq vs {others} other implementations · speed vs OpenSSL (= 1.00×) · linear · longer bar = faster",
                SLH_KEY, f'<div class="grid cols2">{left}{right}</div>', foot)
    stats = {"sign1": me(l1), "signmt": me(lmt), "verify": me(lv), "mt": mt,
             "nsc1": next(v for k, _, _, v in l1 if k == "test"), "nscmt": next(v for k, _, _, v in lmt if k == "test")}
    return html, stats


# --------------------------------------------------------------------------- ML-KEM / ML-DSA: library to library

def ml_lanes(rows, fam):
    """Geomean speedup vs OpenSSL over every op of the family, per library, from the µs medians."""
    fr = [r for r in rows if r["alg"].startswith(fam)]
    libs = list(fr[0]["libs"])
    (ossl,) = [l for l in libs if l.startswith("OpenSSL")]
    lanes = [("me", "clever-pq", "", geomean(r["libs"][ossl] / r["clever_us"] for r in fr))]
    for l in libs:
        name, _, ver = l.partition(" ")
        lanes.append(("base" if l == ossl else "them", name, ver, geomean(r["libs"][ossl] / r["libs"][l] for r in fr)))
    lanes.sort(key=lambda t: -t[3])
    assert lanes[0][0] == "me", (fam, lanes)  # clever-pq is the fastest library in every card
    return lanes, len(fr)


def chart_ml(D):
    cards, stats = [], {}
    for fam in ("ML-KEM", "ML-DSA"):
        machines = (("nat_m5", "Apple M5 Max"), ("nat_zen5", "AMD EPYC Zen 5"))
        got = {key: ml_lanes(D[key], fam) for key, _ in machines}
        top = max(l[3] for lanes, _ in got.values() for l in lanes)  # one scale per family, so M5 and Zen 5 read side by side
        step = nice_step(top, 4)
        vmax = math.ceil(top / step - 1e-9) * step
        for key, mach in machines:
            lanes, n = got[key]
            stats[(fam, key)] = lanes
            cards.append(bar_panel(f"{fam} · {mach}", f"geomean of {n} ops", lanes, lw=118, rh=30, vmax=vmax))
    sub = "Library to library · geomean speedup vs OpenSSL (= 1.00×) over every operation · linear · longer bar = faster"
    foot = ("ML-KEM-768/1024 KeyGen, Encaps, Decaps; ML-DSA-44/65/87 KeyGen, Sign, Verify. Medians of 15 paired rounds "
            "(bench/results/native-*-15r.txt). Full tables: BENCHMARKS.md · interactive: cleverlang.org/pq")
    html = page("ML-KEM & ML-DSA", "ML-KEM (FIPS 203) & ML-DSA (FIPS 204)", sub,
                [("me", "clever-pq"), ("base", "OpenSSL = 1.00×"), ("them", "libcrux · liboqs · RustCrypto")],
                f'<div class="grid cols2">{"".join(cards)}</div>', foot)
    return html, stats


# --------------------------------------------------------------------------- charts 2/3: SLH-DSA-SHA2-128s speed vs OpenSSL

SHORT = {
    "clever-pq": "clever-pq",
    "clever-pq-signer": "clever-pq Signer",
    "clever-pq-no-self-checks": "clever-pq, no self-checks",
    "clever-pq-signer-no-self-checks": "clever-pq Signer, no self-checks",
    "fastslhdsa": "fastslhdsa",
    "fastslhdsa-signer": "fastslhdsa Signer",
    "fastslhdsa-unhardened": "fastslhdsa, no self-checks",
    "fastslhdsa-unhardened-signer": "fastslhdsa Signer, no self-checks",
    "rust-pq": "rust-pq",
    "rust-pq-cached": "rust-pq, top-tree cache",
    "rust-pq-parallel": "rust-pq parallel",
    "rust-pq-parallel-cached": "rust-pq parallel, top-tree cache",
    "conduition": "conduition",
    "conduition-cached": "conduition, root-tree cache",
    "conduition-multithread": "conduition multithread",
    "pycryptodome": "PyCryptodome",
    "rustcrypto": "RustCrypto slh-dsa",
    "boringssl": "BoringSSL",
    "openssl": "OpenSSL",
    "wolfssl": "wolfSSL",
    "circl": "CIRCL",
    "botan": "Botan",
    "slhdsa-c": "slhdsa-c",
    "liboqs": "liboqs",
    "fips205": "fips205",
    "fluhrer": "Fluhrer parallel-sphincsplus",
    "sphincsplus-ref": "SPHINCS+ ref †",
    "sphincsplus-sha2-avx2": "SPHINCS+ sha2-avx2 †",
    "pqclean-clean": "PQClean clean †",
    "pqclean-avx2": "PQClean avx2 †",
}

VARIANT_SUFFIX = ("-signer", "-unhardened-signer", "-unhardened", "-cached", "-parallel-cached", "-parallel",
                  "-multithread", "-no-self-checks", "-signer-no-self-checks")

BASELINE_ID = "openssl"  # every SLH-DSA speed panel is relative to OpenSSL's 1-thread median of that operation


def base_id(i):
    for suf in sorted(VARIANT_SUFFIX, key=len, reverse=True):
        if i.endswith(suf):
            return i[: -len(suf)]
    return i


def is_bench_only(r):
    return bool(r.get("benchmark_only")) or "unhardened" in r["id"]


def label_for(r):
    lab = SHORT.get(r["id"], r["library"])
    if r["scenario"] == "sign" and r["id"] in ("clever-pq", "fastslhdsa", "clever-pq-no-self-checks", "fastslhdsa-unhardened"):
        lab = lab.replace(",", " one-shot,") if "," in lab else lab + " one-shot"
    return lab


def competitors(cmp):
    return sorted({base_id(r["id"]) for r in cmp["rows"]} - {"clever-pq"})


def merged_rows(cmp, unh):
    """Compare-file rows + the benchmark-only no-self-checks rows (never the in-run hardened anchors)."""
    extra = [dict(r) for r in unh["rows"] if r["benchmark_only"]]
    rows = cmp["rows"] + extra
    # Only clever-pq and fastslhdsa fault-harden signing; the chart colours every other library "unhardened".
    for r in rows:
        hardened_family = r["id"].startswith(("clever-pq", "fastslhdsa"))
        assert bool(r.get("hardened")) == (hardened_family and not is_bench_only(r)), r["id"]
    return rows


def fmt_speed(v):
    """'9.66×' below 10×, '43.8×' from 10× up (three significant figures)."""
    return f"{v:.2f}×" if round(v, 2) < 10 else f"{v:.1f}×"


def speed_panels(cmp, unh):
    """[(title, scenario, threads, baseline_row, [(row, speed)])], speed = OpenSSL 1-thread median / row median.

    OpenSSL has no multi-thread signer, so the multi-thread Sign panel is also relative to OpenSSL 1-thread Sign."""
    rows = merged_rows(cmp, unh)
    mt = max(r["threads"] for r in rows if r["scenario"] == "sign")
    out = []
    for title, sc, th in [("Sign · 1 thread", "sign", 1), (f"Sign · {mt} threads (vs OpenSSL 1 thread)", "sign", mt),
                          ("Verify · 1 thread", "verify", 1), ("KeyGen · 1 thread", "keygen", 1)]:
        (base,) = [r for r in rows if r["id"] == BASELINE_ID and r["scenario"] == sc and r["threads"] == 1]
        pr = [r for r in rows if r["scenario"] == sc and r["threads"] == th]
        sp = sorted(((r, base["median_ms"] / r["median_ms"]) for r in pr), key=lambda t: -t[1])
        out.append((title, sc, th, base, sp))
    return out


def anchor_drift(unh):
    """Sign-scenario drift of the hardened anchors between the no-self-checks run and the compare run, in %."""
    return [a["deviation_pct"] for a in unh["anchor_check_vs_published"] if a["scenario"] == "sign"]


# --------------------------------------------------------------------------- markdown

def md_tables(D, S):
    o = []
    p = o.append

    p("## OVERVIEW")
    p("| Suite | Hardware | Compared against | Geomean speedup |")
    p("|---|---|---|---:|")
    for k, hw in [("slh_m5", "Apple M5 Max"), ("slh_zen5", "AMD EPYC 9B45 (Zen 5)"),
                  ("slh_wasm_direct", "WebAssembly (direct emitter)"), ("slh_wasm_llvm", "WebAssembly (LLVM SIMD128)")]:
        s = S[k]
        p(f"| SLH-DSA, 12 sets | {hw} | fastslhdsa 0.1.0 ({s['wins']}/{s['n']} ops faster, {s['min']:.2f}–{s['max']:.2f}×) | **{s['geomean']:.2f}×** |")
    for k, hw in [("pq_m5", "Apple M5 Max"), ("pq_zen5", "AMD EPYC 9B45 (Zen 5)")]:
        for lib, (g, n) in S[k].items():
            suite = "ML-KEM" if n == 6 else "ML-KEM + ML-DSA"
            p(f"| {suite} | {hw} | {lib} ({n} ops) | **{g:.2f}×** |")
    p(f"\nzen5 std link order geomean {S['slh_zen5_std']['geomean']:.3f} wins {S['slh_zen5_std']['wins']}")

    for key, ukey, name in [("cmp_zen5", "zen5", "ZEN5"), ("cmp_m5", "m5", "M5")]:
        cmp, unh = D[key], D["unh"]["platforms"][ukey]
        panels = speed_panels(cmp, unh)
        mt = panels[1][2]
        p(f"\n## SPEED {name} (competitors={len(competitors(cmp))}) drift={anchor_drift(unh)}")
        p("OpenSSL 1T baselines: " + " · ".join(f"{t}: {fmt_time_ms(b['median_ms'])}" for t, _, _, b, _ in panels))
        cells: dict[str, dict] = {}
        order = []
        for pi, (_, sc, th, base, sp) in enumerate(panels):
            for r, v in sp:
                if r["id"] not in cells:
                    cells[r["id"]] = {"r": r}
                    order.append(r["id"])
                cells[r["id"]][pi] = (r, v)
        def sk(i):
            e = cells[i]
            return (0, -e[0][1]) if 0 in e else (1, -e[1][1])
        order.sort(key=sk)
        def cell(e, pi):
            if pi not in e:
                return "—"
            r, v = e[pi]
            c = f"{fmt_speed(v)} · {fmt_time_ms(r['median_ms'])}"
            return f"**{c}**" if r["id"].startswith("clever-pq") else c
        p(f"| Library | Fault-hardened | Sign 1T | Sign {mt}T (vs OpenSSL 1T) | Verify 1T | KeyGen 1T |")
        p("|---|:-:|---:|---:|---:|---:|")
        for i in order:
            e = cells[i]; r = e["r"]
            n = label_for(dict(r, scenario="sign"))
            if is_bench_only(r):
                n += " (benchmark-only)"
            if i.startswith("clever-pq"):
                n = f"**{n}**"
            p(f"| {n} | {'✓' if r['hardened'] else ''} | {cell(e, 0)} | {cell(e, 1)} | {cell(e, 2)} | {cell(e, 3)} |")

    def slh12(rows, title):
        p(f"\n## SLH12 {title}")
        p("| Parameter set | KeyGen | Sign | Verify |")
        p("|---|---:|---:|---:|")
        idx = {(r["set"], r["op"]): r for r in rows}
        for s in SLH_SETS:
            cells = []
            for op in OPS:
                r = idx[(s, op)]
                cells.append(f"{fmt_us(r['clever_us'])} vs {fmt_us(r['fast_us'])} (**{r['ratio']:.2f}×**)")
            p(f"| SLH-DSA-{s} | " + " | ".join(cells) + " |")

    slh12(D["m5"], "M5")
    slh12(D["zen5_rev"], "ZEN5 reversed")
    slh12(D["zen5_std"], "ZEN5 std")

    p("\n## SLH12 WASM")
    p("| Parameter set | KeyGen (direct / LLVM / fastslhdsa) | Sign | Verify |")
    p("|---|---:|---:|---:|")
    idx = {(r["set"], r["op"]): r for r in D["wasm_slh"]}
    for s in SLH_SETS:
        cells = []
        for op in OPS:
            r = idx[(s, op)]
            cells.append(f"{fmt_us(r['direct_us'])} / {fmt_us(r['llvm_us'])} / {fmt_us(r['fast_us'])} "
                         f"(**{r['r_direct']:.2f}×** / {r['r_llvm']:.2f}×)")
        p(f"| SLH-DSA-{s} | " + " | ".join(cells) + " |")
    dfast = sum(r["direct_us"] < r["llvm_us"] for r in D["wasm_slh"])
    p(f"\ndirect faster than llvm: {dfast}/36; slower: " + ", ".join(f"{r['set']} {r['op']}" for r in D["wasm_slh"] if r["direct_us"] >= r["llvm_us"]))

    par, conf = D["par"], D["par_confirm"]
    cnt = {c: sum(r["cls"] == c for r in par) for c in "WPL"}
    fav = sum(r["ratio"] > 1 for r in par)
    p(f"\n## PARALLEL W/P/L {cnt} favorable medians {fav}/144; P rows: " + ", ".join(f"{r['set']} T{r['T']} L{r['L']}" for r in par if r["cls"] == "P"))
    p("| Parameter set | Threads | clever-pq | fastslhdsa | Ratio | 95% CI |")
    p("|---|---:|---:|---:|---:|---|")
    for r in conf:
        p(f"| {r['set']} | {r['T']} | {r['clever_median_ms']:.3f} ms | {r['fast_median_ms']:.3f} ms | {r['ratio']:.3f}× | {r['ci_low']:.3f}–{r['ci_high']:.3f} |")
    p("\n## PARALLEL FULL L=2")
    p("| Parameter set | 1T | 4T | 8T | 16T |")
    p("|---|---:|---:|---:|---:|")
    pidx = {(r["set"], r["T"], r["L"]): r for r in par}
    for s in dict.fromkeys(r["set"] for r in par):
        cells = []
        for T in (1, 4, 8, 16):
            r = pidx[(s, T, 2)]
            c = f"{r['clever_median_ms']:.3f} vs {r['fast_median_ms']:.3f} ms ({r['ratio']:.2f}×)"
            cells.append(f"**{c}**" if r["cls"] == "W" else c + ", tie")
        p(f"| {s} | " + " | ".join(cells) + " |")

    for key, name in [("nat_m5", "M5"), ("nat_zen5", "ZEN5")]:
        rows = D[key]
        for fam in ("ML-KEM", "ML-DSA"):
            fr = [r for r in rows if r["alg"].startswith(fam)]
            libs = list(fr[0]["libs"].keys())
            p(f"\n## {fam} {name}")
            p("| Operation | clever-pq | " + " | ".join(libs) + " |")
            p("|---|---:|" + "---:|" * len(libs))
            for r in fr:
                cs = []
                for l in libs:
                    x = r["ratio"][l]
                    cs.append(f"{r['libs'][l]:.2f} ({'**' + f'{x:.2f}×' + '**' if x >= 1 else f'{x:.2f}×'})")
                p(f"| {r['alg']} {r['op']} | **{r['clever_us']:.2f}** | " + " | ".join(cs) + " |")

    p("\n## WASM PQ")
    p("| Operation | Wasm direct | Wasm LLVM SIMD128 |")
    p("|---|---:|---:|")
    for r in D["wasm_pq"]:
        p(f"| {r['alg']} {r['op']} | {r['direct_us']:.1f} µs | {r['llvm_us']:.1f} µs |")
    llvm_wins = sum(r["llvm_us"] < r["direct_us"] for r in D["wasm_pq"])
    p(f"llvm faster on {llvm_wins}/15; geomean direct/llvm {geomean(r['r_dl'] for r in D['wasm_pq']):.2f}")
    return "\n".join(o)


# --------------------------------------------------------------------------- main

# Figures quoted in README.md / BENCHMARKS.md, asserted on every run against the unrounded JSON medians:
# (panel, row id) -> (OpenSSL 1-thread median ms, row median ms, label drawn at the end of the bar).
# Panels: 0 Sign 1T, 1 Sign multi-thread (vs OpenSSL 1T), 2 Verify 1T, 3 KeyGen 1T.
EXPECT_ZEN5 = {
    (0, "clever-pq-signer-no-self-checks"): (111.8518, 11.5791, "9.66× · 11.58 ms"),
    (1, "clever-pq-signer-no-self-checks"): (111.8518, 2.553, "43.8× · 2.55 ms"),
    (2, "clever-pq"): (0.1129, 0.0271, "4.17× · 27.1 µs"),
    (3, "clever-pq"): (14.5511, 2.0173, "7.21× · 2.02 ms"),
    (0, "clever-pq-signer"): (111.8518, 23.1799, "4.83× · 23.18 ms"),
    (1, "clever-pq-signer"): (111.8518, 5.1008, "21.9× · 5.10 ms"),
}
EXPECT_M5 = {
    (0, "clever-pq-signer-no-self-checks"): (58.4454, 23.2395, "2.51× · 23.24 ms"),
    (1, "clever-pq-signer-no-self-checks"): (58.4454, 1.6162, "36.2× · 1.62 ms"),
    (2, "clever-pq"): (0.0591, 0.0321, "1.84× · 32.1 µs"),
    (3, "clever-pq"): (7.6163, 3.9555, "1.93× · 3.96 ms"),
    (0, "clever-pq-signer"): (58.4454, 44.4847, "1.31× · 44.48 ms"),
    (1, "clever-pq-signer"): (58.4454, 3.0907, "18.9× · 3.09 ms"),
}


def main():
    D = load_all()
    S = overview(D)
    OUT.mkdir(parents=True, exist_ok=True)
    for old in list(OUT.glob("*.svg")) + list(OUT.glob("*.png")):  # drop charts that are no longer generated
        old.unlink()
    html, z = chart_slh(D["cmp_zen5"], D["unh"]["platforms"]["zen5"], "AMD EPYC 9B45 (Zen 5)", "AMD EPYC Zen 5", EXPECT_ZEN5)
    h1 = render(html, OUT / "slhdsa-zen5.png")
    html, m = chart_slh(D["cmp_m5"], D["unh"]["platforms"]["m5"], "Apple M5 Max", "Apple M5 Max", EXPECT_M5)
    h2 = render(html, OUT / "slhdsa-m5.png")
    html, ml = chart_ml(D)
    h3 = render(html, OUT / "mlkem-mldsa.png")

    for name, st in (("Zen 5", z), ("M5 Max", m)):
        print(f"SLH-DSA-SHA2-128s {name}: clever-pq hardened Sign 1T {fmt_speed(st['sign1'])}, {st['mt']}T {fmt_speed(st['signmt'])}, "
              f"Verify {fmt_speed(st['verify'])} · no-self-checks {fmt_speed(st['nsc1'])} / {fmt_speed(st['nscmt'])}")
    for (fam, key), lanes in ml.items():
        print(f"{fam} {key}: " + " · ".join(f"{n} {v:.2f}×" for _, n, _, v in lanes))
    print("SLH-DSA vs fastslhdsa (geomean over 36 ops; Sign vs prevalidated 1T signer):")
    for k in ("slh_m5", "slh_zen5", "slh_zen5_std", "slh_wasm_direct", "slh_wasm_llvm"):
        s = S[k]
        print(f"  {k:16s} geomean {s['geomean']:.3f}x  range {s['min']:.2f}-{s['max']:.2f}x  faster on {s['wins']}/{s['n']}")
    print(f"wrote {OUT.relative_to(ROOT)}/slhdsa-zen5.png (1840x{2 * h1}), slhdsa-m5.png (1840x{2 * h2}), mlkem-mldsa.png (1840x{2 * h3})")
    if "--md" in sys.argv:
        print()
        print(md_tables(D, S))


if __name__ == "__main__":
    main()
