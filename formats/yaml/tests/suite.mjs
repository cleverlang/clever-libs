// The official yaml-test-suite (tests/third_party/yaml-test-suite, data-2022-01-17):
// for each case, (1) does js-yaml agree with the suite, (2) do we, (3) do we agree with
// js-yaml (loadAll, error reason and mark included) -- (3) is the gate.
import { readdirSync, existsSync, readFileSync, statSync } from "node:fs";
import { open } from "./yaml.mjs";
import { reference, agree } from "./compare.mjs";
const T = new URL("third_party/yaml-test-suite/", import.meta.url).pathname;
const Y = open(new URL("../out/dist/clever_yaml.wasm", import.meta.url).pathname);
const verbose = process.argv.includes("-v");

// the values of a JSON text stream (in.json may hold several)
function jsonStream(t) {
  const out = []; let i = 0;
  while (true) {
    while (i < t.length && /\s/.test(t[i])) i++;
    if (i >= t.length) break;
    let j = i, depth = 0, str = false;
    for (; j < t.length; j++) {
      const c = t[j];
      if (str) { if (c === "\\") j++; else if (c === '"') { str = false; if (depth === 0) { j++; break; } } continue; }
      if (c === '"') str = true;
      else if (c === "{" || c === "[") depth++;
      else if (c === "}" || c === "]") { depth--; if (depth === 0) { j++; break; } }
      else if (depth === 0 && /\s/.test(c)) break;
    }
    out.push(JSON.parse(t.slice(i, j))); i = j;
  }
  return out;
}

const cases = [];
for (const id of readdirSync(T).sort()) {
  const d = T + id;
  if (!statSync(d).isDirectory() || id.startsWith(".") || id === "name" || id === "tags") continue;
  if (existsSync(d + "/in.yaml")) cases.push([id, d]);
  else for (const sub of readdirSync(d).sort()) if (existsSync(`${d}/${sub}/in.yaml`)) cases.push([`${id}/${sub}`, `${d}/${sub}`]);
}

let n = 0, refSpec = 0, ourSpec = 0, same = 0;
const diffs = [];
for (const [id, d] of cases) {
  n++;
  const text = readFileSync(d + "/in.yaml", "utf8");
  const shouldFail = existsSync(d + "/error");
  const want = existsSync(d + "/in.json") ? JSON.stringify(jsonStream(readFileSync(d + "/in.json", "utf8"))) : null;
  const ref = reference(text, { all: true, indent: 0 });
  let got;
  try { got = Y.toJson(text, { all: true, indent: 0 }); } catch (e) { got = { crash: String(e) }; }
  const specOk = (r) => shouldFail ? !!r.error : (want === null ? !r.error : r.json === want);
  if (specOk(ref)) refSpec++;
  if (specOk(got)) ourSpec++;
  if (agree(ref, got)) same++;
  else diffs.push(id);
  if (verbose && !agree(ref, got)) console.log("DIFF", id, JSON.stringify(text).slice(0, 200), "\n ref:", JSON.stringify(ref).slice(0, 300), "\n got:", JSON.stringify(got).slice(0, 300));
}
console.log(`yaml-test-suite: ${n} cases; js-yaml matches the suite on ${refSpec}, clever-yaml on ${ourSpec}; clever-yaml == js-yaml on ${same}/${n}`);
if (diffs.length) console.log("differ from js-yaml:", diffs.join(" "));
process.exitCode = diffs.length ? 1 : 0;
