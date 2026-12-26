import { open } from "./yaml.mjs";
import { reference, agree } from "./compare.mjs";
const Y = open(new URL("../out/dist/clever_yaml.wasm", import.meta.url).pathname);
const cases = process.argv.slice(2).length ? process.argv.slice(2) : [
  "a: 1", "- a\n- b\n", "x: [1, 2, {a: b}]\n", "k: 'it''s'\n", 'q: "a\\tb\\u263A"\n',
  "lit: |\n  line1\n  line2\n", "fold: >-\n  a\n  b\n\n  c\n", "a: &x 1\nb: *x\n", "n: ~\nb: true\nf: 1.5\ni: 0x1F\no: 0o17\ninf: .inf\n",
  "d: 2001-12-14t21:59:43.10-05:00\n", "? a\n: b\n", "{a: 1, b: [x, y]}", "a:\n  b:\n    c: 1\n  d: 2\n",
  "<<: {a: 1}\nb: 2\n", "a: 1\na: 2\n", "- [a, b]: c\n", "--- 1\n--- 2\n", "", "# c\n", "a: b: c", "key: \"unterminated",
  "a: !!str 1\nb: !!int '7'\nc: !!binary aGVsbG8=\n", "%YAML 1.2\n---\na\n", "- &a [*a]\n", "a:\n\t- b\n",
];
let ok = 0, bad = 0;
for (const t of cases) {
  const ref = reference(t);
  let got;
  try { got = Y.toJson(t); } catch (e) { got = { crash: String(e) }; }
  if (agree(ref, got)) ok++; else { bad++; console.log("DIFF", JSON.stringify(t), "\n ref:", JSON.stringify(ref), "\n got:", JSON.stringify(got)); }
}
console.log(`ok ${ok} bad ${bad}`);
