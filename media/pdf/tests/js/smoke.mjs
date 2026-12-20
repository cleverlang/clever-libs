import { loadPdfWasm } from "./pdfwasm.mjs";
import { createRequire } from "node:module";
const require = createRequire("/Users/betterclever/projects/clever/bench-clevertools/rivals/");
const { PDFDocument, StandardFonts, degrees } = require("pdf-lib");
const P = loadPdfWasm(process.argv[2]);
const doc = await PDFDocument.create();
const font = await doc.embedFont(StandardFonts.Helvetica);
for (let i = 0; i < 3; i++) { const p = doc.addPage([300 + i, 400]); p.drawText("Page " + (i + 1), { x: 50, y: 300, font, size: 24 }); }
doc.setTitle("Hello é");
for (const objstm of [false, true]) {
  const bytes = await doc.save({ useObjectStreams: objstm });
  console.log("objstm", objstm, "bytes", bytes.length);
  console.log("count", P.pageCount(bytes));
  console.log(JSON.stringify(P.info(bytes)));
  console.log(JSON.stringify(P.fonts(bytes)));
  for (const f of [0, 1]) {
    const out = P.rewrite(bytes, f);
    const d2 = await PDFDocument.load(out);
    console.log("rewrite flags", f, out.length, "pdf-lib pages", d2.getPageCount());
  }
  const as = P.assemble([bytes, bytes], [[1, 2, 90], [2, 0, 0], [1, 0, 180], [1, 0, 0]]);
  const d3 = await PDFDocument.load(as);
  console.log("assemble", as.length, d3.getPageCount(), d3.getPages().map((p) => p.getRotation().angle + ":" + p.getWidth()));
}
