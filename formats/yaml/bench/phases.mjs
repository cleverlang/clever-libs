// Where the time goes in Y.toJson / Y.load on the 5 MB benchmark document (LLVM wasm):
// encodeInto, clever_yaml_load, clever_yaml_emit_json (indent 2 and 0), TextDecoder, JSON.parse.
//   node bench/phases.mjs [wasm]
import { readFileSync } from "node:fs";
import { performance } from "node:perf_hooks";
const R = "/Users/betterclever/projects/clever/bench-clevertools/rivals/node_modules";
const yaml = (await import(`${R}/js-yaml/index.js`)).default;
const { createYaml } = await import("../js/clever_yaml.mjs");
const Y = createYaml(readFileSync(process.argv[2] || new URL("../out/dist/clever_yaml.wasm", import.meta.url)));
const records = JSON.parse(readFileSync("/Users/betterclever/projects/clever/bench-clevertools/data/data.json", "utf8"));
const OPTS = { lineWidth: -1, noRefs: true };
const out = []; let size = 0;
for (let i = 0; size < 5 << 20; i++) { const r = { ...records[i % records.length], id: i }; out.push(r); size += yaml.dump([r], OPTS).length; }
const t = yaml.dump(out, OPTS);
const ex = Y.ex;
Y.toJson(t); Y.toJson(t, { indent: 0 });
// the wrapper's regions after a call: find them by re-running with a probe
const med = (f, n = 15) => { const v = []; for (let i = 0; i < n; i++) { const a = performance.now(); f(); v.push(performance.now() - a); } v.sort((a, b) => a - b); return v[n >> 1]; };
const enc = new TextEncoder();
const buf = new Uint8Array(3 * t.length);
console.log("encodeInto", med(() => enc.encodeInto(t, buf)).toFixed(2));
const j2 = Y.toJson(t).json, j0 = Y.toJson(t, { indent: 0 }).json;
console.log("toJson indent 2", med(() => Y.toJson(t)).toFixed(2), "indent 0", med(() => Y.toJson(t, { indent: 0 })).toFixed(2));
const jb = enc.encode(j2), dec = new TextDecoder();
console.log("TextDecoder of", (jb.length / 1e6).toFixed(1), "MB", med(() => dec.decode(jb)).toFixed(2));
console.log("JSON.parse indent0", med(() => JSON.parse(j0)).toFixed(2));
console.log("js-yaml load", med(() => yaml.load(t), 7).toFixed(2), "stringify", med(() => JSON.stringify(yaml.load(t), null, 2), 7).toFixed(2));
// raw exports: load alone
const at = Object.keys(ex).filter((k) => k.startsWith("clever_yaml"));
