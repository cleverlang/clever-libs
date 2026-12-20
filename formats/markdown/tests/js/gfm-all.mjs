// Every example of the GFM spec (cmark-gfm 0.29.0.gfm.x: 672, CommonMark 0.29 + extensions)
// in GFM mode against its expected HTML. Differences are expected where CommonMark changed
// between 0.29 and 0.31.2 (tests/gfm-known-diffs.txt lists them, each one checked by hand);
// anything else fails.
//   node tests/js/gfm-all.mjs WASM [--verbose] [--write-known]
import { readFileSync, writeFileSync, existsSync } from "node:fs";
import { loadMarkdown } from "../../js/clever-markdown.mjs";
const here = new URL("..", import.meta.url).pathname;
const args = process.argv.slice(2);
const md = await loadMarkdown(readFileSync(args[0]));
const text = readFileSync(`${here}/gfm-spec.txt`, "utf8");
const ex = [];
text.replace(/^`{32} example( \w+)?\n([\s\S]*?)^\.\n([\s\S]*?)^`{32}$/gm, (_, kind, m, h) => { ex.push({ kind: (kind || "").trim(), m: m.replace(/→/g, "\t"), h: h.replace(/→/g, "\t") }); });
const knownFile = `${here}/gfm-known-diffs.txt`;
const known = new Set(existsSync(knownFile) ? readFileSync(knownFile, "utf8").split("\n").filter((l) => /^\d/.test(l)).map((l) => +l.split(/\s/)[0]) : []);
let ok = 0; const diff = [], unexpected = [];
ex.forEach((e, i) => {
  const got = md.toHtml(e.m, { gfm: true });
  if (got === e.h) { ok++; return; }
  diff.push(i + 1);
  if (!known.has(i + 1)) unexpected.push(i + 1);
  if (args.includes("--verbose") && !known.has(i + 1)) console.log(`--- ${i + 1} ${e.kind}\n${JSON.stringify(e.m)}\nwant ${JSON.stringify(e.h)}\ngot  ${JSON.stringify(got)}`);
});
if (args.includes("--write-known")) writeFileSync(knownFile, diff.map((n) => `${n}`).join("\n") + "\n");
console.log(`GFM spec (all ${ex.length} examples, GFM mode): ${ok} equal; ${diff.length} differ (${diff.length - unexpected.length} known: extensions on, CommonMark 0.29->0.31)${unexpected.length ? "; UNEXPECTED: " + unexpected.join(" ") : ""}`);
process.exit(unexpected.length ? 1 : 0);
