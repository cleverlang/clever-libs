// The test corpus: PDFs generated here with pdf-lib, @cantoo/pdf-lib (encryption) and by
// hand (structures the libraries do not write: incremental updates, inherited attributes,
// nested page trees, every stream filter, broken cross-reference data). No personal files.
//   node tests/js/corpus.mjs OUTDIR   -> OUTDIR/*.pdf and OUTDIR/manifest.json
import { writeFileSync, mkdirSync, readFileSync } from "node:fs";
import { deflateSync } from "node:zlib";
import { createRequire } from "node:module";
const require = createRequire("/Users/betterclever/projects/clever/bench-clevertools/rivals/");
const PL = require("pdf-lib");
const CL = require("@cantoo/pdf-lib");
const out = process.argv[2];
mkdirSync(out, { recursive: true });
const manifest = {};
const put = (name, bytes, meta = {}) => { writeFileSync(`${out}/${name}`, bytes); manifest[name] = meta; };
const enc = (s) => Buffer.from(s, "latin1");

async function textDoc(lib, n, { title, w = 595, h = 842, rotate = 0, image } = {}) {
  const doc = await lib.PDFDocument.create();
  const font = await doc.embedFont(lib.StandardFonts.Helvetica);
  const bold = await doc.embedFont(lib.StandardFonts.TimesRomanBold);
  let img = null;
  if (image) img = await doc.embedJpg(readFileSync(image));
  for (let i = 0; i < n; i++) {
    const p = doc.addPage([w + (i % 3), h]);
    p.drawText(`Page ${i + 1} of ${n}`, { x: 40, y: h - 60, font: bold, size: 20 });
    for (let l = 0; l < 30; l++) p.drawText(`line ${l} lorem ipsum dolor sit amet ${i * 31 + l}`, { x: 40, y: h - 100 - l * 16, font, size: 11 });
    if (img && i % 2 === 0) p.drawImage(img, { x: 40, y: 40, width: 200, height: 120 });
    if (rotate) p.setRotation(lib.degrees((rotate * i) % 360));
  }
  if (title) { doc.setTitle(title); doc.setAuthor("Ünïcødé Author ✓"); doc.setSubject("clever-pdf test"); doc.setKeywords(["a", "b"]); }
  return doc;
}

// ---- pdf-lib documents
for (const [n, objstm] of [[1, false], [3, true], [3, false], [25, true], [120, false]]) {
  const doc = await textDoc(PL, n, { title: `doc ${n}` });
  put(`pdflib-${n}${objstm ? "-objstm" : ""}.pdf`, await doc.save({ useObjectStreams: objstm }), { pages: n });
}
{
  const doc = await textDoc(PL, 6, { title: "rotated", rotate: 90, w: 300, h: 500 });
  doc.getPage(1).setCropBox(10, 10, 200, 300);
  put("pdflib-rotated.pdf", await doc.save(), { pages: 6 });
}
{
  const doc = await textDoc(PL, 8, { image: "/Users/betterclever/projects/clever/bench-clevertools/data/thumb-256.jpg" });
  put("pdflib-images.pdf", await doc.save(), { pages: 8 });
}
{
  const doc = await textDoc(PL, 2, { title: "attachments" });
  await doc.attach(enc("hello attachment\n".repeat(50)), "hello.txt", { mimeType: "text/plain", description: "A text file" });
  await doc.attach(new Uint8Array(3000).map((_, i) => (i * 7) & 255), "data.bin", { mimeType: "application/octet-stream" });
  put("pdflib-attach.pdf", await doc.save(), { pages: 2, attachments: ["hello.txt", "data.bin"] });
}
// ---- encrypted (@cantoo/pdf-lib, every cipher it writes)
for (const alg of ["RC4-40", "RC4-128", "AES-128", "AES-256"]) {
  for (const [user, owner] of [["", "owner1"], ["user1", "owner1"]]) {
    const doc = await textDoc(CL, 3, { title: `enc ${alg}` });
    doc.encrypt({ userPassword: user, ownerPassword: owner, algorithm: alg, allowWeakCryptography: true, permissions: { printing: "highResolution" } });
    put(`enc-${alg}-${user ? "user" : "nouser"}.pdf`, await doc.save({ useObjectStreams: false }), { pages: 3, user, owner });
  }
}

// ---- hand-written structures
// objects: [num, body] with streams as {dict, data}; returns bytes with a classic xref
function build(objs, { trailer = "", header = "%PDF-1.4\n", xref = "classic", junkBefore = "" } = {}) {
  const parts = [enc(junkBefore + header + "%\xE2\xE3\xCF\xD3\n")];
  let pos = parts[0].length;
  const offs = {};
  for (const [num, body] of objs) {
    offs[num] = pos - junkBefore.length;
    let b;
    if (typeof body === "string") b = enc(`${num} 0 obj\n${body}\nendobj\n`);
    else b = Buffer.concat([enc(`${num} 0 obj\n${body.dict.replace("LEN", String(body.data.length))}\nstream\n`), Buffer.from(body.data), enc("\nendstream\nendobj\n")]);
    parts.push(b); pos += b.length;
  }
  const size = Math.max(...objs.map((o) => o[0])) + 1;
  const xo = pos - junkBefore.length;
  let x = `xref\n0 ${size}\n0000000000 65535 f \n`;
  for (let i = 1; i < size; i++) x += offs[i] !== undefined ? `${String(offs[i]).padStart(10, "0")} 00000 n \n` : "0000000000 65535 f \n";
  x += `trailer\n<</Size ${size} ${trailer}>>\nstartxref\n${xo}\n%%EOF\n`;
  parts.push(enc(x));
  return { bytes: Buffer.concat(parts), offs, xo, size };
}
const content = (s) => s;
const page = (parent, contents, extra = "") => `<</Type/Page/Parent ${parent} 0 R/Contents ${contents} 0 R${extra}>>`;
const text = (t) => `BT /F1 18 Tf 50 700 Td (${t}) Tj ET`;
{
  // a nested tree, attributes inherited from Pages nodes (Resources, MediaBox, Rotate)
  const objs = [
    [1, "<</Type/Catalog/Pages 2 0 R>>"],
    [2, "<</Type/Pages/Kids[3 0 R 4 0 R]/Count 5/Resources<</Font<</F1 20 0 R>>>>/MediaBox[0 0 400 600]>>"],
    [3, "<</Type/Pages/Parent 2 0 R/Kids[5 0 R 6 0 R]/Count 2/Rotate 90>>"],
    [4, "<</Type/Pages/Parent 2 0 R/Kids[7 0 R 8 0 R 9 0 R]/Count 3/MediaBox[0 0 500 300]>>"],
    [5, page(3, 10)], [6, page(3, 11, "/Rotate 180")], [7, page(4, 12)], [8, page(4, 13, "/MediaBox[0 0 200 200]")], [9, page(4, 14, "/CropBox[10 10 100 100]")],
    [10, { dict: "<</Length LEN>>", data: text("inherit one") }],
    [11, { dict: "<</Length LEN>>", data: text("inherit two") }],
    [12, { dict: "<</Length LEN>>", data: text("inherit three") }],
    [13, { dict: "<</Length LEN>>", data: text("inherit four") }],
    [14, { dict: "<</Length LEN>>", data: text("inherit five") }],
    [20, "<</Type/Font/Subtype/Type1/BaseFont/Helvetica>>"],
  ];
  put("hand-inherit.pdf", build(objs, { trailer: "/Root 1 0 R" }).bytes, { pages: 5 });
  // the same with every filter on the content streams, an indirect /Length and comments
  const ahx = (s) => Buffer.from(s).toString("hex").replace(/(.{20})/g, "$1\n") + ">";
  const a85 = (s) => { const b = Buffer.from(s); let o = ""; for (let i = 0; i < b.length; i += 4) { const c = b.subarray(i, i + 4); const n = c.length; const p = Buffer.concat([c, Buffer.alloc(4 - n)]); let v = p.readUInt32BE(0); if (v === 0 && n === 4) { o += "z"; continue; } const d = []; for (let k = 0; k < 5; k++) { d.unshift(String.fromCharCode(33 + (v % 85))); v = Math.floor(v / 85); } o += d.slice(0, n + 1).join(""); } return o + "~>"; };
  const rl = (s) => { const b = Buffer.from(s); const o = []; for (let i = 0; i < b.length; i += 100) { const c = b.subarray(i, i + 100); o.push(c.length - 1, ...c); } o.push(128); return Buffer.from(o); };
  const lzw = (s) => { // LZW with EarlyChange 1, as the spec's encoder
    const b = Buffer.from(s); const dict = new Map(); for (let i = 0; i < 256; i++) dict.set(String.fromCharCode(i), i);
    let next = 258, width = 9, acc = 0, nb = 0; const out = [];
    const emit = (c) => { acc = (acc << width) | c; nb += width; while (nb >= 8) { out.push((acc >> (nb - 8)) & 255); nb -= 8; } acc &= (1 << nb) - 1; };
    emit(256); let w = "";
    for (const ch of b) { const c = String.fromCharCode(ch); if (dict.has(w + c)) { w += c; continue; } emit(dict.get(w)); dict.set(w + c, next++); if (next + 1 > (1 << width) && width < 12) width++; w = c; }
    if (w) emit(dict.get(w)); emit(257); if (nb) out.push((acc << (8 - nb)) & 255); return Buffer.from(out);
  };
  const objs2 = [
    [1, "<</Type/Catalog/Pages 2 0 R>> % a comment"],
    [2, "<</Type/Pages/Kids[3 0 R 4 0 R 5 0 R 6 0 R 7 0 R]/Count 5/Resources<</Font<</F1 20 0 R>>>>/MediaBox[0 0 400 600]>>"],
    [3, page(2, 10)], [4, page(2, 11)], [5, page(2, 12)], [6, page(2, 13)], [7, page(2, 14)],
    [10, { dict: "<</Length 21 0 R/Filter/ASCIIHexDecode>>", data: ahx(text("hex filter")) }],
    [11, { dict: "<</Length LEN/Filter/ASCII85Decode>>", data: a85(text("ascii85 filter")) }],
    [12, { dict: "<</Length LEN/Filter/RunLengthDecode>>", data: rl(text("runlength filter")) }],
    [13, { dict: "<</Length LEN/Filter/LZWDecode>>", data: lzw(text("lzw filter lzw filter lzw filter")) }],
    [14, { dict: "<</Length LEN/Filter[/ASCII85Decode/FlateDecode]>>", data: a85(deflateSync(text("chained filters"))) }],
    [20, "<</Type/Font/Subtype/Type1/BaseFont/Helvetica>>"],
  ];
  objs2.push([21, String(ahx(text("hex filter")).length)]);
  put("hand-filters.pdf", build(objs2, { trailer: "/Root 1 0 R" }).bytes, { pages: 5 });

  // broken: wrong startxref, then junk before the header, then no xref at all
  const good = build(objs, { trailer: "/Root 1 0 R" });
  const s = good.bytes.toString("latin1");
  put("broken-startxref.pdf", enc(s.replace(/startxref\n\d+/, "startxref\n999999")), { pages: 5, recovered: true });
  put("broken-noxref.pdf", enc(s.slice(0, good.xo) + "%%EOF\n"), { pages: 5, recovered: true });
  put("broken-offsets.pdf", enc(s.replace(/(\n)(5 0 obj)/, "$1        $2")), { pages: 5, recovered: true });
  put("junk-before-header.pdf", build(objs, { trailer: "/Root 1 0 R", junkBefore: "GARBAGE BEFORE THE HEADER\n" }).bytes, { pages: 5 });
  // an incremental update: page 2 replaced (rotated, new contents), a page added, /Prev chain
  const upd = [
    [3, "<</Type/Pages/Parent 2 0 R/Kids[5 0 R 6 0 R 30 0 R]/Count 3/Rotate 90>>"],
    [2, "<</Type/Pages/Kids[3 0 R 4 0 R]/Count 6/Resources<</Font<</F1 20 0 R>>>>/MediaBox[0 0 400 600]>>"],
    [6, page(3, 31, "/Rotate 270")], [30, page(3, 32)],
    [31, { dict: "<</Length LEN>>", data: text("updated page") }],
    [32, { dict: "<</Length LEN>>", data: text("added page") }],
  ];
  let b = good.bytes; let tail = [];
  let pos = b.length; const offs = {};
  for (const [num, body] of upd) {
    offs[num] = pos;
    const x = typeof body === "string" ? enc(`${num} 0 obj\n${body}\nendobj\n`) : Buffer.concat([enc(`${num} 0 obj\n${body.dict.replace("LEN", String(body.data.length))}\nstream\n`), enc(body.data), enc("\nendstream\nendobj\n")]);
    tail.push(x); pos += x.length;
  }
  let x = "xref\n";
  for (const num of Object.keys(offs).map(Number).sort((a, b) => a - b)) x += `${num} 1\n${String(offs[num]).padStart(10, "0")} 00000 n \n`;
  x += `trailer\n<</Size 33/Root 1 0 R/Prev ${good.xo}>>\nstartxref\n${pos}\n%%EOF\n`;
  put("incremental.pdf", Buffer.concat([b, ...tail, enc(x)]), { pages: 6 });
  // a cross-reference stream with the PNG Up predictor and an object stream (written by hand)
  {
    const pre = enc("%PDF-1.5\n%\xE2\xE3\xCF\xD3\n");
    const c = enc(text("xref stream page"));
    const o4 = Buffer.concat([enc(`4 0 obj\n<</Length ${c.length}>>\nstream\n`), c, enc("\nendstream\nendobj\n")]);
    const members = [[1, "<</Type/Catalog/Pages 2 0 R>>"], [2, "<</Type/Pages/Kids[3 0 R]/Count 1/MediaBox[0 0 300 300]>>"], [3, "<</Type/Page/Parent 2 0 R/Contents 4 0 R/Resources<</Font<</F1 6 0 R>>>>>>"], [6, "<</Type/Font/Subtype/Type1/BaseFont/Courier>>"]];
    let hdr = "", body = ""; for (const [n, v] of members) { hdr += `${n} ${body.length} `; body += v + "\n"; }
    const osd = deflateSync(enc(hdr + body));
    const o5 = Buffer.concat([enc(`5 0 obj\n<</Type/ObjStm/N ${members.length}/First ${hdr.length}/Filter/FlateDecode/Length ${osd.length}>>\nstream\n`), osd, enc("\nendstream\nendobj\n")]);
    const off4 = pre.length, off5 = off4 + o4.length, off7 = off5 + o5.length;
    const rows = [[0, 0, 0], [2, 5, 0], [2, 5, 1], [2, 5, 2], [1, off4, 0], [1, off5, 0], [2, 5, 3], [1, off7, 0]];
    const raw = []; let prev = [0, 0, 0, 0, 0];
    for (const [t, f2, f3] of rows) { const row = [t, (f2 >> 16) & 255, (f2 >> 8) & 255, f2 & 255, f3]; raw.push(2, ...row.map((v, i) => (v - prev[i]) & 255)); prev = row; }
    const xd = deflateSync(Buffer.from(raw));
    const o7 = Buffer.concat([enc(`7 0 obj\n<</Type/XRef/Size 8/W[1 3 1]/Root 1 0 R/Filter/FlateDecode/DecodeParms<</Predictor 12/Columns 5>>/Length ${xd.length}>>\nstream\n`), xd, enc(`\nendstream\nendobj\nstartxref\n${off7}\n%%EOF\n`)]);
    put("xrefstream-predictor.pdf", Buffer.concat([pre, o4, o5, o7]), { pages: 1 });
  }
}
// ---- a trailer /Root that is not a usable catalog (pdf-lib's PDFParser.maybeRecoverRoot
// takes the last /Type /Catalog; pdf.js 4 rejects most of these: "Invalid PDF structure" /
// "Invalid Root reference"). meta.pdflib: pdf-lib's page count, or "error"; meta.error: the
// clever-pdf error code expected (pdf.js and pdf-lib both fail too).
{
  const doc = await textDoc(PL, 3, { title: "root" });
  const s = Buffer.from(await doc.save({ useObjectStreams: false })).toString("latin1");
  const body = s.slice(0, s.lastIndexOf("\nxref") + 1);
  const num = (re) => re.exec(s)[1];
  const pagesN = num(/(\d+) 0 obj\s*<<\s*\/Type \/Pages/), catN = num(/(\d+) 0 obj\s*<<\s*\/Type \/Catalog/);
  const pageN = num(/(\d+) 0 obj\s*<<\s*\/Type \/Page\s/);
  const tr = (root) => body + `trailer\n<< ${root} >>\n%%EOF\n`;
  const rp = (n, text, meta) => put(`root-${n}.pdf`, enc(text), meta);
  // no cross-reference table, /Root -> the /Pages node (pdf-lib output repaired by hand)
  rp("pages-noxref", tr(`/Root ${pagesN} 0 R`), { pages: 3, pdflib: 3 });
  // ... and no catalog anywhere: a catalog is synthesized over the /Pages node
  const noCat = body.replace(new RegExp(`\n${catN} 0 obj\\s*<<\\s*/Type /Catalog[\\s\\S]*?endobj\n`), "\n");
  rp("pages-nocatalog", noCat + `trailer\n<< /Root ${pagesN} 0 R >>\n%%EOF\n`, { pages: 3, pdflib: "error" });
  // /Root -> a page (a leaf), no xref
  rp("page-leaf", tr(`/Root ${pageN} 0 R`), { pages: 3, pdflib: 3 });
  // /Root missing, not a reference, dangling; no trailer at all
  rp("missing", tr("/Size 99"), { pages: 3, pdflib: 3 });
  rp("not-ref", tr("/Root 5"), { pages: 3, pdflib: 3 });
  rp("dangling", tr("/Root 999 0 R"), { pages: 3, pdflib: 3 });
  rp("no-trailer", body + "%%EOF\n", { pages: 3, pdflib: 3 });
  // a valid cross-reference table whose trailer's /Root dangles / names the /Pages node
  rp("dangling-xref", s.replace(/\/Root \d+ 0 R/, "/Root 999 0 R"), { pages: 3, pdflib: 3 });
  rp("pages-xref", s.replace(/\/Root \d+ 0 R/, `/Root ${pagesN} 0 R`), { pages: 3, pdflib: 3 });
  // two catalogs: a later one (higher number) over a one-page tree
  const kid1 = /\/Kids \[\s*(\d+ 0 R)/.exec(s)[1];
  const two = body + `900 0 obj\n<< /Type /Pages /Kids [ ${kid1} ] /Count 1 >>\nendobj\n901 0 obj\n<< /Type /Catalog /Pages 900 0 R >>\nendobj\n`;
  rp("two-catalogs-root-first", two + `trailer\n<< /Root ${catN} 0 R >>\n%%EOF\n`, { pages: 3, pdflib: 3 });   // /Root wins (pdf.js opens it)
  rp("two-catalogs-root-pages", two + `trailer\n<< /Root ${pagesN} 0 R >>\n%%EOF\n`, { pages: 1, pdflib: 1 });
  rp("two-catalogs-no-trailer", two + "%%EOF\n", { pages: 1, pdflib: 1 });
  // the catalog in an object stream, /Root of the cross-reference stream -> /Pages
  const o = Buffer.from(await doc.save({ useObjectStreams: true })).toString("latin1");
  const xs = /\/Root (\d+) 0 R/.exec(o);
  const pg2 = (await PL.PDFDocument.load(Buffer.from(o, "latin1"))).catalog.get(PL.PDFName.of("Pages")).objectNumber;
  if (String(pg2).length === xs[1].length) rp("pages-objstm", o.replace(/\/Root \d+ 0 R/, `/Root ${pg2} 0 R`), { pages: 3, pdflib: 3 });
  else throw new Error("root-pages-objstm: number widths differ");
  // nothing like a catalog or a page tree: an error (32, no document catalog)
  rp("nothing", "%PDF-1.4\n1 0 obj\n<< /Foo 1 >>\nendobj\ntrailer\n<< /Root 1 0 R >>\n%%EOF\n", { error: 32, pdflib: "error" });
  rp("dangling-nocatalog", noCat + "trailer\n<< /Root 999 0 R >>\n%%EOF\n", { error: 32, pdflib: "error" });
}
writeFileSync(`${out}/manifest.json`, JSON.stringify(manifest, null, 1));
console.log(`corpus: ${Object.keys(manifest).length} files in ${out}`);
