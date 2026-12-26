// JSON -> YAML vs js-yaml: yaml.dump(JSON.parse(text), { lineWidth: -1, noRefs: true }) on
// generated JSON (tricky strings, numbers, keys, nesting) and on the yaml-test-suite's JSON;
// every output must be byte-identical, every invalid text an error.
// usage: node tests/dump.mjs [iterations] [seed]
import { readdirSync, existsSync, readFileSync, statSync, writeFileSync } from "node:fs";
import { open } from "./yaml.mjs";
import { spawnSync } from "node:child_process";
import { yaml } from "./compare.mjs";
const Y = open(new URL("../out/dist/clever_yaml.wasm", import.meta.url).pathname);
const N = +(process.argv[2] ?? 20000);
let seed = +(process.argv[3] ?? 7) >>> 0;
const rnd = () => { seed ^= seed << 13; seed >>>= 0; seed ^= seed >>> 17; seed ^= seed << 5; seed >>>= 0; return seed / 4294967296; };
const pick = (a) => a[Math.floor(rnd() * a.length)];
const strAtoms = ["", "a", "abc", " ", "  lead", "trail ", "x y", "a: b", "a:b", "a #b", "a#b", "#c", "- x", "-x", "-", "?", "? x", ":", "::",
  "null", "Null", "~", "true", "False", "yes", "No", "on", "OFF", "y", "n", "123", "-1", "1.5", "1e3", "0x1F", "0o17", "0b1", "1_000", ".inf", "-.Inf", ".nan",
  "2001-12-14", "2001-12-14t21:59:43.10-05:00", "1:30", "190:20:30.15", "<<", "=", "&a", "*a", "!t", "|", ">", "'q'", '"d"', "%p", "@x", "`b`", "[a]", "{b}", ",",
  "multi\nline", "end\n", "\nlead", "two\n\n", "\n", "\n\n", " \nx", "\n x", "tab\tin", "\t", "cr\r", "nul\u0000", "bell\u0007", "esc\u001b", "del\u007f", "nel\u0085", "nbsp\u00a0",
  "ls\u2028", "ps\u2029", "bom\ufeff", "\ufffe", "é", "日本", "😀", "a😀", "\ud800", "x\udc00y", "'", "it's", "\\", "back\\slash", "q\"q", "ü\u0000", "0", "00", "-0", "+1",
  "a".repeat(1030), "b ".repeat(600), "\u0001".repeat(300), "k\n".repeat(3)];
function str() {
  let s = pick(strAtoms);
  if (rnd() < 0.3) s += pick(strAtoms);
  return s;
}
function num() {
  return pick([0, -0, 1, -1, 42, 1.5, -2.25, 1e21, 1e-7, 5e-7, 1.5e-7, 123456789012345680000, 0.1, 1 / 3, 2 ** 53, 2 ** 53 + 2, -1e300, 1e308, 4.9e-324, 13.436424411240122, 100, 1e6]);
}
function val(d) {
  const r = rnd();
  if (d > 5 || r < 0.35) return pick([null, true, false, num(), str(), str()]);
  if (r < 0.6) return Array.from({ length: Math.floor(rnd() * 4) }, () => val(d + 1));
  const o = {};
  const k = Math.floor(rnd() * 5);
  for (let i = 0; i < k; i++) o[rnd() < 0.2 ? String(Math.floor(rnd() * 20)) : str()] = val(d + 1);
  return o;
}
// raw JSON text variants: duplicates, escapes, odd numbers, whitespace
function raw(v) {
  let t = JSON.stringify(v, null, rnd() < 0.5 ? 2 : 0);
  if (rnd() < 0.2) t = t.replace(/"/g, (m, i) => m);
  if (rnd() < 0.1) t = "  \n" + t + " \t\r\n";
  if (rnd() < 0.1) t = t.replace(/\{"/, '{"dup": 1, "dup": [2], "');
  if (rnd() < 0.1) t = t.replace(/"a"/g, '"\\u0061"').replace(/é/g, "\\u00e9").replace(/😀/g, "\\ud83d\\ude00");
  if (rnd() < 0.05) t = t.replace(/\d+/, (m) => m + "e400");
  if (rnd() < 0.05) t = t.slice(0, Math.floor(rnd() * t.length)); // truncated: invalid
  if (rnd() < 0.03) t = t.replace(/,/, ",,");
  return t;
}
const enc = new TextEncoder();
let bad = 0, invalid = 0, n = 0, unstable = 0;
function check(t) {
  n++;
  let ref;
  try { ref = { yaml: yaml.dump(JSON.parse(t), { lineWidth: -1, noRefs: true }) }; } catch (e) { ref = { error: e.name }; }
  let got;
  try { got = Y.toYaml(enc.encode(t)); } catch (e) { got = { crash: String(e) }; }
  const ok = ref.yaml !== undefined ? got.yaml === ref.yaml : !!got.error;
  if (ref.error) invalid++;
  if (!ok && ref.yaml !== undefined && got.yaml !== undefined) {
    // js-yaml's output for a text can change within a process after many dumps (seen with
    // node 24): ask a fresh process before counting a disagreement
    const fresh = spawnSync(process.execPath, ["-e", `const y = require(${JSON.stringify(yaml.__path)}); process.stdout.write(y.dump(JSON.parse(require("fs").readFileSync(0, "utf8")), { lineWidth: -1, noRefs: true }))`], { input: t });
    if (fresh.stdout.toString() === got.yaml) { unstable++; return; }
  }
  if (!ok) {
    bad++;
    if (bad <= 12) {
      let i = 0;
      if (ref.yaml !== undefined && got.yaml !== undefined) while (ref.yaml[i] === got.yaml[i]) i++;
      const w = (x) => JSON.stringify(x === undefined ? x : x.slice(Math.max(0, i - 40), i + 80));
      console.log("DIFF", JSON.stringify(t).slice(0, 200), "\n at", i, "ref:", ref.yaml !== undefined ? w(ref.yaml) : JSON.stringify(ref), "\n got:", got.yaml !== undefined ? w(got.yaml) : JSON.stringify(got));
    }
  }
}
// the suite's JSON documents
const T = new URL("third_party/yaml-test-suite/", import.meta.url).pathname;
if (existsSync(T)) for (const id of readdirSync(T)) {
  const d = T + id;
  if (!statSync(d).isDirectory()) continue;
  for (const f of [d + "/in.json", ...(existsSync(d + "/in.yaml") ? [] : readdirSync(d).map((s) => `${d}/${s}/in.json`))]) {
    if (existsSync(f)) { const t = readFileSync(f, "utf8"); try { JSON.parse(t); check(t); } catch { /* streams of several values */ } }
  }
}
for (let i = 0; i < N; i++) check(raw(val(0)));
console.log(`dump: ${n} JSON texts (${invalid} invalid), ${bad} disagreements${unstable ? `, ${unstable} where in-process js-yaml drifted and a fresh js-yaml agrees with us` : ""}`);
process.exitCode = bad ? 1 : 0;
