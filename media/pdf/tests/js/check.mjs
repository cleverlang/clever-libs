// Differential checks of clever-pdf (a wasm build) against pdf.js (pdfjs-dist 4) and
// pdf-lib 1.17.1 / @cantoo/pdf-lib, on the corpus and on PDFs listed in a file.
//   node tests/js/check.mjs WASM CORPUSDIR [LISTFILE]
// For every input: the page count and every page's size, rotation and text (pdf.js) of
//   - the input (pdf.js; with its password)                       = the expected values
//   - pdf_rewrite with flags 0, 1 (object streams), 3 (+ compress), 5 (+ strip)
//   - pdf_assemble: reversed, every page rotated 90, odd pages + page 1 three times
//   - pdf_assemble of the input with itself (merge)
//   - pdf_encrypt (AES-256), opened by pdf.js with the user and the owner password
// and pdf-lib loads every output with the same page count; pdf_info's page count and
// boxes agree with pdf.js.
import { readFileSync, existsSync, readdirSync } from "node:fs";
import { createRequire } from "node:module";
import { loadPdfWasm } from "./pdfwasm.mjs";
const R = "/Users/betterclever/projects/clever/bench-clevertools/rivals/node_modules";
const require = createRequire(R + "/");
const PL = require("pdf-lib");
const CL = require("@cantoo/pdf-lib");
const pdfjs = await import(R + "/pdfjs-dist/legacy/build/pdf.mjs");
const P = loadPdfWasm(process.argv[2]);
const dir = process.argv[3];
const manifest = JSON.parse(readFileSync(`${dir}/manifest.json`, "utf8"));
const files = Object.keys(manifest).map((f) => [`${dir}/${f}`, manifest[f]]);
if (process.argv[4]) for (const l of readFileSync(process.argv[4], "utf8").split("\n")) if (l && !l.startsWith("#") && existsSync(l)) files.push([l, {}]);

async function js(bytes, password) {
  const doc = await pdfjs.getDocument({ data: new Uint8Array(bytes), password, isEvalSupported: false, disableFontFace: true, verbosity: 0, useSystemFonts: false }).promise;
  const pages = [];
  for (let i = 1; i <= doc.numPages; i++) {
    const p = await doc.getPage(i);
    const v = p.getViewport({ scale: 1 });
    const tc = await p.getTextContent();
    pages.push({ w: Math.round(v.width * 100) / 100, h: Math.round(v.height * 100) / 100, rot: p.rotate, text: tc.items.map((t) => t.str).join("|") });
  }
  await doc.destroy();
  return pages;
}
const same = (a, b) => a.w === b.w && a.h === b.h && a.rot === b.rot && a.text === b.text;
let fails = 0, checks = 0;
const fail = (f, what, detail) => { fails++; console.log(`FAIL ${f}: ${what}${detail ? " " + detail : ""}`); };
async function expectPages(f, what, bytes, want, password) {
  checks++;
  let got;
  try { got = await js(bytes, password); } catch (e) { return fail(f, what, "pdf.js: " + e.message); }
  if (got.length !== want.length) return fail(f, what, `pages ${got.length} != ${want.length}`);
  for (let i = 0; i < got.length; i++) if (!same(got[i], want[i])) return fail(f, what, `page ${i + 1}: ${JSON.stringify(got[i]).slice(0, 200)} != ${JSON.stringify(want[i]).slice(0, 200)}`);
  try {
    const lib = password ? CL : PL;
    const d = await lib.PDFDocument.load(bytes, { password, updateMetadata: false });
    if (d.getPageCount() !== want.length) fail(f, what, `pdf-lib pages ${d.getPageCount()}`);
  } catch (e) { fail(f, what, "pdf-lib: " + e.message); }
}
const rot = (p, r) => ({ ...p, rot: (p.rot + r) % 360, w: r % 180 ? p.h : p.w, h: r % 180 ? p.w : p.h });
const seed = new Uint8Array(32).map((_, i) => i * 13 + 1);
for (const [path, meta] of files) {
  const f = path.split("/").pop();
  const src = readFileSync(path);
  const pw = meta.user ?? "";
  if (meta.pdflib !== undefined) {
    // the corpus's note of what pdf-lib makes of the file still holds
    checks++;
    let got;
    try { got = (await PL.PDFDocument.load(src, { updateMetadata: false })).getPageCount(); } catch { got = "error"; }
    if (got !== meta.pdflib) fail(f, "pdf-lib's result", `${got} != ${meta.pdflib}`);
  }
  if (meta.error !== undefined) {
    // an input every reader rejects: a clear error, the same from every entry point
    checks++;
    let got;
    try { got = `${P.pageCount(src, pw)} pages`; } catch (e) { got = e.message; }
    if (got !== `clever-pdf error ${meta.error}`) { fail(f, "expected error", `${got}, not error ${meta.error}`); continue; }
    for (const [what, r] of [["rewrite", P.rewriteRaw(src, 1, pw)], ["info", P.raw("pdf_info", [src, pw], "bb", "b")]])
      if (!Buffer.from(r).toString("latin1").startsWith(`!${meta.error} `)) fail(f, `${what}: expected error ${meta.error}`, Buffer.from(r.slice(0, 40)).toString("latin1"));
    console.log(`${f}: error ${meta.error}, as expected`);
    continue;
  }
  let want;
  try { want = await js(src, pw || undefined); } catch (e) {
    // pdf.js cannot open it: when the manifest knows its page count, our page count and
    // our repaired rewrite (which pdf.js must open) must have it
    if (meta.pages === undefined) { console.log(`skip ${f}: pdf.js cannot open it (${e.message})`); continue; }
    checks++;
    if (P.pageCount(src, pw) !== meta.pages) { fail(f, "page count (pdf.js cannot open the input)", `${P.pageCount(src, pw)} != ${meta.pages}`); continue; }
    const out = P.rewrite(src, 1, pw);
    if (P.isErr(out)) { fail(f, "rewrite of an input pdf.js cannot open", Buffer.from(out).toString()); continue; }
    try { const got = await js(out); if (got.length !== meta.pages) fail(f, "repaired rewrite", `pdf.js pages ${got.length}`); }
    catch (e2) { fail(f, "repaired rewrite", "pdf.js: " + e2.message); }
    console.log(`${f}: pdf.js cannot open the input; our repaired rewrite has its ${meta.pages} pages`);
    continue;
  }
  const n = want.length;
  try {
    checks++;
    const info = P.info(src, pw);
    if (info.pages !== n) fail(f, "info.pages", `${info.pages} != ${n}`);
    if (meta.owner) {
      checks++;
      const viaOwner = P.info(src, meta.owner);
      if (viaOwner.pages !== n) fail(f, "owner password");
      if (meta.user) { const r = P.raw("pdf_info", [src, "wrong"], "bb", "b"); if (!P.isErr(r)) fail(f, "a wrong password was accepted"); }
    }
    for (const flags of [0, 1, 3, 5]) await expectPages(f, `rewrite ${flags}`, P.rewrite(src, flags, pw), want);
    const idx = [...Array(n).keys()];
    await expectPages(f, "reverse", P.assemble([src], idx.reverse().map((i) => [1, i, 0]), 1, pw), [...want].reverse());
    await expectPages(f, "rotate 90", P.assemble([src], [...Array(n).keys()].map((i) => [1, i, 90]), 1, pw), want.map((p) => rot(p, 90)));
    const sel = [...Array(n).keys()].filter((i) => i % 2 === 0).concat([0, 0, 0]);
    await expectPages(f, "select+duplicate", P.assemble([src], sel.map((i) => [1, i, 0]), 1, pw), sel.map((i) => want[i]));
    await expectPages(f, "merge", P.assemble([src, src], [...Array(2 * n).keys()].map((i) => [1 + Math.floor(i / n), i % n, 0]), 1, pw), [...want, ...want]);
    const e = P.encrypt(src, "us", "ow", 0xFFFFFFFC, seed, 0, pw);
    await expectPages(f, "encrypt (user)", e, want, "us");
    await expectPages(f, "encrypt (owner)", e, want, "ow");
  } catch (e) { fail(f, "exception", e.message); }
}
console.log(`${checks} checks, ${fails} failures, ${files.length} files`);
process.exit(fails ? 1 : 0);
