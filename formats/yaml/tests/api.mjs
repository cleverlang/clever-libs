// The wrapper's validate and tidy against js-yaml 4.1.0 on every yaml-test-suite input and
// on fuzzed variants: validate(t) is null exactly when yaml.load(t) does not throw (with
// all: yaml.loadAll), with js-yaml's reason; tidy(t) equals
// yaml.dump(JSON.parse(JSON.stringify(yaml.load(t))), { lineWidth: -1, noRefs: true }).
//   node tests/api.mjs
import { readdirSync, existsSync, readFileSync, statSync } from "node:fs";
import { open } from "./yaml.mjs";
import { yaml, agree } from "./compare.mjs";
const Y = open(new URL("../out/dist/clever_yaml.wasm", import.meta.url).pathname);
const T = new URL("third_party/yaml-test-suite/", import.meta.url).pathname;
const texts = [];
for (const id of readdirSync(T)) {
  const d = T + id;
  if (!statSync(d).isDirectory() || id.startsWith(".")) continue;
  if (existsSync(d + "/in.yaml")) texts.push(readFileSync(d + "/in.yaml", "utf8"));
  else for (const s of readdirSync(d)) if (existsSync(`${d}/${s}/in.yaml`)) texts.push(readFileSync(`${d}/${s}/in.yaml`, "utf8"));
}
let seed = 99;
const rnd = () => { seed ^= seed << 13; seed >>>= 0; seed ^= seed >>> 17; seed ^= seed << 5; seed >>>= 0; return seed / 4294967296; };
const n0 = texts.length;
for (let i = 0; i < 4000; i++) {
  let t = texts[Math.floor(rnd() * n0)];
  const p = Math.floor(rnd() * (t.length + 1));
  t = t.slice(0, p) + [" ", "\n", ":", "- ", "[", "'", "&a ", "*a"][Math.floor(rnd() * 8)] + t.slice(p);
  texts.push(t);
}
texts.push("&a [*a]", "", "--- 1\n--- 2\n", "a: 2001-12-14\n", "a: .nan\n", "b: !!binary aGk=\n");
let bad = 0, valid = 0, tidied = 0;
for (const t of texts) {
  for (const all of [false, true]) {
    let ref = null;
    try { all ? yaml.loadAll(t) : yaml.load(t); } catch (e) { ref = e; }
    const got = Y.validate(t, { all });
    let ok;
    if (ref === null) ok = got === null;
    else if (!(ref instanceof yaml.YAMLException)) ok = got !== null && got.code === 59; // RangeError: depth
    else ok = got !== null && agree({ error: { reason: ref.reason, line: ref.mark?.line, column: ref.mark?.column } }, { error: got });
    if (!ok) { bad++; if (bad < 10) console.log("validate DIFF", all, JSON.stringify(t).slice(0, 120), ref && ref.reason, JSON.stringify(got)); }
    if (ref === null) valid++;
  }
  // tidy
  let want;
  try { const v = JSON.stringify(yaml.load(t)); want = v === undefined ? undefined : yaml.dump(JSON.parse(v), { lineWidth: -1, noRefs: true }); } catch { want = null; }
  if (want === undefined || want === null) continue; // load error / no document / circular: toJson's (tested elsewhere)
  const got = Y.tidy(t);
  if (got.yaml !== want) { bad++; if (bad < 10) console.log("tidy DIFF", JSON.stringify(t).slice(0, 120), JSON.stringify(want).slice(0, 120), JSON.stringify(got).slice(0, 160)); }
  else tidied++;
}
console.log(`api: ${texts.length} texts; validate agrees with yaml.load/loadAll (${valid} valid), tidy equal on ${tidied}; ${bad} disagreements`);
process.exitCode = bad ? 1 : 0;
