// Both Wasm modules of a directory against a reader and a writer that go a byte at a time.
//     node tests/wasm/run.mjs DIR [CASES]
import { readFileSync } from "node:fs";
import * as C from "../../wasm/clever_csv.mjs";

const dir = process.argv[2] ?? "out/dist";
const cases = Number(process.argv[3] ?? 20000);
let seed = 1;
const below = (n) => { seed = (Math.imul(seed, 1103515245) + 12345) >>> 0; return (seed >>> 8) % n; };
const PIECES = ["a", "b", "xy", ",", ",", ",", '"', '"', '""', "\r", "\n", "\r\n", " ", ";", "=", "é", "😀",
  "\u0000", '"a,b"', '","', "a".repeat(70), '"' + "q".repeat(130) + '"'].map((s) => new TextEncoder().encode(s));

function oracle(b, flags) {
  const rows = [];
  let i = 0;
  while (i < b.length) {
    if (flags & C.SKIP_BLANK && (b[i] === 13 || b[i] === 10)) { i++; continue; }
    const row = [];
    const start = i;
    let f = [], s = 0, quoteAt = 0, open = true;
    for (; i < b.length && open; i++) {
      const c = b[i];
      if (s === 2) { if (c === 34) s = 3; else f.push(c); }
      else if (c === 34) {
        if (s === 0) { s = 2; quoteAt = i; }
        else if (s === 3) { f.push(34); s = 2; }
        else return { code: 4, offset: i };
      } else if (c === 44 || c === 10 || c === 13) {
        row.push(f); f = []; s = 0;
        if (c !== 44) { open = false; if (c === 13 && b[i + 1] === 10) i++; }
      } else if (s === 3) return { code: 5, offset: i };
      else { f.push(c); s = 1; }
    }
    if (open) {
      if (s === 2) return { code: 3, offset: quoteAt };
      row.push(f);
    }
    if (!(flags & C.FLEXIBLE) && rows.length && row.length !== rows[0].length) return { code: 6, offset: start };
    rows.push(row);
  }
  return { rows };
}

function fail(name, b, why) {
  console.error(`FAIL ${name}: ${why}\n  input ${Buffer.from(b).toString("hex")}`);
  process.exit(1);
}

for (const name of ["clever_csv.wasm", "clever_csv.simd.wasm"]) {
  const bytes = readFileSync(`${dir}/${name}`);
  const imports = WebAssembly.Module.imports(new WebAssembly.Module(bytes)).length;
  if (imports !== 0) { console.error(`FAIL ${name}: ${imports} imports`); process.exit(1); }
  const csv = await C.CleverCsv.load(bytes);
  if (csv.parse('a,"b ""c"""\r\n').get(0, 1) !== 'b "c"') fail(name, [], "the example of clever_csv.mjs");
  seed = 1;
  let ok = 0;
  for (let k = 0; k < cases; k++) {
    const b = Uint8Array.from(Array.from({ length: below(24) }, () => [...PIECES[below(PIECES.length)]]).flat());
    const flags = [0, C.FLEXIBLE, C.SKIP_BLANK, C.FLEXIBLE | C.SKIP_BLANK][below(4)];
    const want = oracle(b, flags);
    let t = null;
    try { t = csv.parse(b, 44, flags); } catch (e) {
      if (!(e instanceof C.CsvError)) throw e;
      if (e.code !== want.code || e.offset !== want.offset) fail(name, b, `${e.message}, not ${JSON.stringify(want)}`);
      continue;
    }
    if (!want.rows || t.records !== want.rows.length) fail(name, b, `${t.records} records`);
    want.rows.forEach((row, r) => {
      if (t.columns(r) !== row.length) fail(name, b, `record ${r} has ${t.columns(r)} fields`);
      row.forEach((f, c) => {
        if (Buffer.compare(Buffer.from(f), Buffer.from(t.bytes(r, c))) !== 0) fail(name, b, `field ${r}, ${c}`);
        const bare = !f.some((x) => x === 44 || x === 34 || x === 10 || x === 13);
        const text = Buffer.from(f).toString("latin1");
        const csvText = bare ? text : `"${text.replaceAll('"', '""')}"`;
        if (Buffer.from(csv.field(Uint8Array.from(f))).toString("latin1") !== csvText) fail(name, f, "written");
      });
    });
    ok++;
  }
  console.log(`ok ${name}: 0 imports, ${cases} inputs, ${ok} of them valid`);
}
