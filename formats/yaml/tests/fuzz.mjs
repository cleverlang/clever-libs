// Differential fuzzing vs js-yaml: random edits of the yaml-test-suite inputs and of
// generated documents. Every input must give js-yaml's JSON, or its error reason and mark.
// usage: node tests/fuzz.mjs [iterations] [seed]
import { readdirSync, existsSync, readFileSync, statSync } from "node:fs";
import { open } from "./yaml.mjs";
import { reference, agree } from "./compare.mjs";
const T = new URL("third_party/yaml-test-suite/", import.meta.url).pathname;
const Y = open(new URL("../out/dist/clever_yaml.wasm", import.meta.url).pathname);
const N = +(process.argv[2] ?? 20000);
let seed = +(process.argv[3] ?? 12345) >>> 0;
const rnd = () => { seed ^= seed << 13; seed >>>= 0; seed ^= seed >>> 17; seed ^= seed << 5; seed >>>= 0; return seed / 4294967296; };
const pick = (a) => a[Math.floor(rnd() * a.length)];

const corpus = [];
for (const id of readdirSync(T)) {
  const d = T + id;
  if (!statSync(d).isDirectory() || id.startsWith(".")) continue;
  if (existsSync(d + "/in.yaml")) corpus.push(readFileSync(d + "/in.yaml", "utf8"));
  else for (const sub of readdirSync(d)) if (existsSync(`${d}/${sub}/in.yaml`)) corpus.push(readFileSync(`${d}/${sub}/in.yaml`, "utf8"));
}

const atoms = [" ", "  ", "\n", "\t", "-", "- ", ":", ": ", "?", "? ", ",", "[", "]", "{", "}", "#", "&a", "*a", "!", "!!", "!!str", "!!int",
  "!!map", "!!seq", "!!set", "!!binary", "!!float", "!!null", "!!bool", "!!omap", "!!pairs", "!!timestamp", "<<", "|", ">", "|-", ">+", "|2", "'", '"', "\\", "\\x41", "\\u263A", "\\U0001F600",
  "---", "...", "%YAML 1.2", "%TAG ! tag:x,1:", "0x1F", "0o17", "1e3", "-0", ".inf", "-.Inf", ".NaN", "~", "null", "true", "False", "123", "1_000", "0b101", "+12",
  "2001-12-14", "2001-12-14t21:59:43.10-05:00", "a", "key", "é", "😀", " ", "\u0085", "\r", "\r\n", "__proto__", "1", "x y", "aGVsbG8="];

function generate(depth = 0) {
  const r = rnd();
  const ind = "  ".repeat(depth);
  if (depth > 3 || r < 0.3) return pick(atoms.filter((x) => !/\n/.test(x))) + (rnd() < 0.3 ? " " + pick(atoms) : "");
  if (r < 0.55) { let s = ""; const k = 1 + Math.floor(rnd() * 4); for (let i = 0; i < k; i++) s += `\n${ind}- ${generate(depth + 1)}`; return s; }
  if (r < 0.8) { let s = ""; const k = 1 + Math.floor(rnd() * 4); for (let i = 0; i < k; i++) s += `\n${ind}${pick(["a", "b", "k" + i, '"q"', "'s'", "? x", "<<", "1", "~"])}: ${generate(depth + 1)}`; return s; }
  if (r < 0.9) return "[" + Array.from({ length: Math.floor(rnd() * 4) }, () => generate(depth + 2).trim()).join(", ") + "]";
  return "{" + Array.from({ length: Math.floor(rnd() * 4) }, (_, i) => `k${i}: ${generate(depth + 2).trim()}`).join(", ") + "}";
}

function mutate(t) {
  const k = 1 + Math.floor(rnd() * 3);
  for (let i = 0; i < k; i++) {
    const p = Math.floor(rnd() * (t.length + 1));
    const m = rnd();
    if (m < 0.35) t = t.slice(0, p) + pick(atoms) + t.slice(p);
    else if (m < 0.6) t = t.slice(0, p) + t.slice(p + 1 + Math.floor(rnd() * 3));
    else if (m < 0.75) { const q = Math.floor(rnd() * (t.length + 1)); t = t.slice(0, p) + t.slice(Math.min(p, q), Math.max(p, q)) + t.slice(p); }
    else if (m < 0.9) t = t.slice(0, p) + pick([" ", "\n", "\t", "  "]) + t.slice(p);
    else { const lines = t.split("\n"); const j = Math.floor(rnd() * lines.length); lines.splice(j, 0, lines[Math.floor(rnd() * lines.length)]); t = lines.join("\n"); }
  }
  return t;
}

let bad = 0, errs = 0;
const t0 = Date.now();
for (let it = 0; it < N; it++) {
  const base = rnd() < 0.6 ? pick(corpus) : generate();
  let text = rnd() < 0.85 ? mutate(base) : base;
  // as bytes: a lone surrogate (from the edits) becomes U+FFFD, as TextEncoder makes it
  text = new TextDecoder().decode(new TextEncoder().encode(text));
  const all = rnd() < 0.5;
  const ref = reference(text, { all, indent: 2 });
  if (ref.error) errs++;
  let got;
  try { got = Y.toJson(text, { all, indent: 2 }); } catch (e) { got = { crash: String(e) }; }
  if (!agree(ref, got)) {
    bad++;
    if (bad <= 15) console.log("DIFF all=" + all, JSON.stringify(text), "\n ref:", JSON.stringify(ref).slice(0, 400), "\n got:", JSON.stringify(got).slice(0, 400));
  }
}
console.log(`fuzz: ${N} inputs (${errs} js-yaml errors), ${bad} disagreements, ${((Date.now() - t0) / 1000).toFixed(1)} s`);
process.exitCode = bad ? 1 : 0;
