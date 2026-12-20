// The CommonMark spec (commonmark-spec 0.31.2) and the GFM extension examples through the
// wasm builds, against commonmark.js 0.31.2 (byte for byte) and the spec's expected HTML.
//   node tests/js/spec.mjs WASM [--verbose] [--gfm-spec FILE]
import { readFileSync } from "node:fs";
import { loadMarkdown } from "../../js/clever-markdown.mjs";
const R = process.env.RIVALS || "/Users/betterclever/projects/clever/bench-clevertools/rivals/node_modules";
const cm = await import(`${R}/commonmark/lib/index.js`);
const spec = (await import(`${R}/commonmark-spec/index.js`)).default;
const args = process.argv.slice(2);
const verbose = args.includes("--verbose");
const only = args.find((a) => a.startsWith("--only="))?.slice(7);
const wasms = args.filter((a) => a.endsWith(".wasm"));
const gfmIdx = args.indexOf("--gfm-spec");
let failed = 0;
for (const w of wasms) {
  const md = await loadMarkdown(readFileSync(w));
  const p = new cm.Parser(), r = new cm.HtmlRenderer();
  let okRef = 0, okSpec = 0, okGfmMode = 0;
  const bad = [];
  for (const t of spec.tests) {
    if (only && !only.split(",").includes(String(t.number))) continue;
    const src = t.markdown.replace(/→/g, "\t"), want = t.html.replace(/→/g, "\t");
    const ref = r.render(p.parse(src));
    const got = md.toHtml(src);
    if (got === ref) okRef++; else bad.push(t.number);
    if (got === want) okSpec++;
    if (verbose && got !== ref) console.log(`--- ${t.number} (${t.section})\n${JSON.stringify(src)}\nwant ${JSON.stringify(ref)}\ngot  ${JSON.stringify(got)}`);
  }
  console.log(`${w}: CommonMark spec: ${okRef}/${spec.tests.length} equal to commonmark.js, ${okSpec}/${spec.tests.length} equal to the spec's HTML`);
  if (bad.length) { console.log(`  differ: ${bad.join(" ")}`); failed++; }
  if (gfmIdx >= 0) {
    const text = readFileSync(args[gfmIdx + 1], "utf8");
    const ex = [];
    text.replace(/^`{32} example (table|strikethrough|autolink|tagfilter|disabled)\n([\s\S]*?)^\.\n([\s\S]*?)^`{32}$/gm, (_, kind, m, h) => { ex.push({ kind, m: m.replace(/→/g, "\t"), h: h.replace(/→/g, "\t") }); });
    let ok = 0; const gb = [];
    ex.forEach((e, i) => { const got = md.toHtml(e.m, { gfm: true }); if (got === e.h) ok++; else { gb.push(`${i}:${e.kind}`); if (verbose) console.log(`--- gfm ${i} ${e.kind}\n${JSON.stringify(e.m)}\nwant ${JSON.stringify(e.h)}\ngot  ${JSON.stringify(got)}`); } });
    console.log(`${w}: GFM extension examples: ${ok}/${ex.length}${gb.length ? "  differ: " + gb.join(" ") : ""}`);
    if (gb.length) failed++;
  }
}
process.exit(failed ? 1 : 0);
