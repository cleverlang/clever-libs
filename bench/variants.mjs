// A/B of wasm builds (same sources, other clang flags) on the benchmark's medium and large
// documents: Y.toJson, Y.load, Y.toYaml medians (bench-clevertools' race).
//   node bench/variants.mjs a.wasm b.wasm ...
import { readFileSync } from "node:fs";
const B = "/Users/betterclever/projects/clever/bench-clevertools";
const { race, R, D, fmtMs } = await import(`${B}/lib.mjs`);
const yaml = (await import(`${R}/js-yaml/index.js`)).default;
const { createYaml } = await import("../dist/clever_yaml.mjs");
const OPTS = { lineWidth: -1, noRefs: true };
const records = JSON.parse(readFileSync(`${D}/data.json`, "utf8"));
const build = (bytes) => { const out = []; let size = 0; for (let i = 0; size < bytes; i++) { const r = { ...records[i % records.length], id: i }; out.push(r); size += yaml.dump([r], OPTS).length; } return yaml.dump(out, OPTS); };
const docs = { medium: build(100 << 10), large: build(5 << 20) };
const mods = process.argv.slice(2).map((p) => [p.split("/").pop(), createYaml(readFileSync(p))]);
for (const [name, t] of Object.entries(docs)) {
  const j = JSON.stringify(yaml.load(t), null, 2);
  for (const [k, f] of [["toJson", (Y) => () => Y.toJson(t)], ["load", (Y) => () => Y.load(t)], ["toYaml", (Y) => () => Y.toYaml(j)]]) {
    const fns = Object.fromEntries(mods.map(([m, Y]) => [m, f(Y)]));
    const r = await race(fns, { rounds: 7, ms: name === "large" ? 400 : 150 });
    console.log(`${k} ${name}: ` + mods.map(([m]) => `${m} ${fmtMs(r[m])}`).join("  "));
  }
}
