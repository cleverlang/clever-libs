// The C build (out/dist/clever_yaml.c via tests/c/yj) against the wasm on every yaml-test-suite
// input and a generated large document: the same JSON or the same error code.
//   node tests/cdiff.mjs out/test/yj
import { readdirSync, existsSync, statSync, writeFileSync, mkdirSync } from "node:fs";
import { execFileSync } from "node:child_process";
import { open } from "./yaml.mjs";
const Y = open(new URL("../out/dist/clever_yaml.wasm", import.meta.url).pathname);
const yj = process.argv[2];
const T = new URL("third_party/yaml-test-suite/", import.meta.url).pathname;
const files = [];
for (const id of readdirSync(T)) {
  const d = T + id;
  if (!statSync(d).isDirectory()) continue;
  if (existsSync(d + "/in.yaml")) files.push(d + "/in.yaml");
  else for (const s of readdirSync(d)) if (existsSync(`${d}/${s}/in.yaml`)) files.push(`${d}/${s}/in.yaml`);
}
// a generated document of every scalar kind, nested, ~1 MB
const tmp = new URL("../out/test/", import.meta.url).pathname;
mkdirSync(tmp, { recursive: true });
let big = "";
for (let i = 0; i < 6000; i++) big += `- id: ${i}\n  name: "n\\u00e9 ${i}"\n  f: ${i * 1.25e-3}\n  ok: ${i % 2 === 0}\n  t: [a, 'b', {c: ~}]\n  s: |\n    line ${i}\n    more\n  x: &a${i} {k: v}\n  y: *a${i}\n`;
writeFileSync(tmp + "big.yaml", big);
files.push(tmp + "big.yaml");
const out = execFileSync(yj, files, { maxBuffer: 1 << 30 });
let at = 0, bad = 0, n = 0;
const dec = new TextDecoder();
for (const f of files) {
  const nl = out.indexOf(10, at);
  const [path, code, len] = dec.decode(out.subarray(at, nl)).split("\t");
  const json = dec.decode(out.subarray(nl + 1, nl + 1 + Number(len)));
  at = nl + 1 + Number(len) + 1;
  if (path !== f) throw new Error("yj output out of step at " + f);
  const w = Y.toJson(new Uint8Array(execFileSync("cat", [f])));
  const same = w.json !== undefined ? code === "0" && json === w.json : Number(code) === w.error.code;
  n++;
  if (!same) { bad++; if (bad < 10) console.log("DIFF", f, code, JSON.stringify(w).slice(0, 200)); }
}
console.log(`C build vs wasm: ${n} inputs, ${bad} differences`);
process.exitCode = bad ? 1 : 0;
