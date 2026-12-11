// Writes clever-pdf outputs for qpdf --check (tests/run.sh step 4):
//   node tests/js/qpdf_outputs.mjs WASM CORPUSDIR OUTDIR
import { readFileSync, writeFileSync, mkdirSync } from "node:fs";
import { loadPdfWasm } from "./pdfwasm.mjs";
const [wasm, dir, out] = process.argv.slice(2);
const P = loadPdfWasm(wasm);
mkdirSync(out, { recursive: true });
const manifest = JSON.parse(readFileSync(`${dir}/manifest.json`, "utf8"));
for (const [f, meta] of Object.entries(manifest)) {
  const src = readFileSync(`${dir}/${f}`);
  const pw = meta.user ?? "";
  for (const flags of [0, 1, 3]) {
    const o = P.rewriteRaw(src, flags, pw);
    if (!P.isErr(o)) writeFileSync(`${out}/${f.replace(/\.pdf$/, "")}-${flags}.pdf`, o);
  }
}
