// Large documents vs js-yaml 4.1.0, both directions: the benchmark's inputs (yaml.dump of
// data/data.json's records from bench-clevertools, 100 KB and 5 MB) and a generated ~4 MB
// document of every scalar style, nested block and flow collections, anchors, merge keys,
// comments and multi-line scalars. YAML -> JSON must equal JSON.stringify(yaml.load(t), null, 2)
// and JSON -> YAML yaml.dump(JSON.parse(j), { lineWidth: -1, noRefs: true }), byte for byte.
//   node tests/big.mjs
import { readFileSync, existsSync } from "node:fs";
import { open } from "./yaml.mjs";
import { yaml } from "./compare.mjs";
const Y = open(new URL("../out/dist/clever_yaml.wasm", import.meta.url).pathname);
const OPTS = { lineWidth: -1, noRefs: true };
const DATA = "/Users/betterclever/projects/clever/bench-clevertools/data/data.json";

const docs = {};
if (existsSync(DATA)) {
  const records = JSON.parse(readFileSync(DATA, "utf8"));
  const build = (bytes) => {
    const out = []; let size = 0;
    for (let i = 0; size < bytes; i++) { const r = { ...records[i % records.length], id: i }; out.push(r); size += yaml.dump([r], OPTS).length; }
    return yaml.dump(out, OPTS);
  };
  docs["data.json 100 KB"] = build(100 << 10);
  docs["data.json 5 MB"] = build(5 << 20);
}
let g = "# generated\ndefaults: &d {retries: 3, timeout: 1.5e+1, on: true}\nitems:\n";
for (let i = 0; i < 9000; i++) {
  g += `  - id: ${i}  # comment ${i}\n    <<: *d\n    name: "caf\\u00e9 \\t${i}"\n    single: 'it''s ${i}'\n    plain: hello world ${i}\n`;
  g += `    hex: 0x${i.toString(16)}\n    oct: 0o${(i % 512).toString(8)}\n    neg: -${i}.25\n    inf: ${i % 3 ? ".inf" : "-.Inf"}\n    nul: ${i % 2 ? "~" : "null"}\n`;
  g += `    date: 2001-12-${String(1 + (i % 28)).padStart(2, "0")}\n    flow: [a, 'b', "c", {k: v${i}, n: ${i}}]\n`;
  g += `    lit: |\n      line one ${i}\n        indented\n      last\n    fold: >-\n      folded ${i}\n      text\n\n      para\n`;
  g += `    anchor: &x${i} {deep: {deeper: [${i}, ${i + 1}]}}\n    alias: *x${i}\n    ? complex key ${i}\n    : value\n`;
}
docs["generated 4 MB"] = g;

let bad = 0;
for (const [name, t] of Object.entries(docs)) {
  const v = yaml.load(t);
  const wantJson = JSON.stringify(v, null, 2);
  const got = Y.toJson(t);
  const okJ = got.json === wantJson;
  const j = JSON.stringify(v, null, 2);
  const wantYaml = yaml.dump(JSON.parse(j), OPTS);
  const gotY = Y.toYaml(j);
  const okY = gotY.yaml === wantYaml;
  if (!okJ || !okY) bad++;
  console.log(`  ${name} (${(t.length / 1024).toFixed(0)} KB): yaml->json ${okJ ? "equal" : "DIFFERS"}, json->yaml ${okY ? "equal" : "DIFFERS"}`);
}
console.log(`big: ${Object.keys(docs).length} documents, ${bad} differ`);
process.exitCode = bad ? 1 : 0;
