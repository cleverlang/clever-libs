// yyjson 0.12.0 compiled by emscripten (-O3 -msimd128; bench/wasm/yy.c), timed as
// bench/wasm/bench.mjs times clever-json: ns per call, median of ROUNDS rounds.
//   node --no-maglev bench/wasm/yy.mjs out/wasm/yyjson.mjs FILE parse|roundtrip [ITERS] [ROUNDS]
import { readFileSync } from "node:fs";
import { pathToFileURL } from "node:url";
const [modPath, file, op, itersArg = "20", roundsArg = "5"] = process.argv.slice(2);
const M = await (await import(pathToFileURL(modPath).href)).default();
const doc = readFileSync(file);
const p = M._yy_alloc(doc.length + 64);
M.HEAPU8.set(doc, p);
const f = op === "parse" ? () => M._yy_read(p, doc.length) : () => M._yy_roundtrip(p, doc.length);
if (!f()) throw new Error("yyjson failed");
for (let k = 0; k < 3; k++) f();
const times = [];
for (let r = 0; r < Number(roundsArg); r++) {
  const t0 = process.hrtime.bigint();
  for (let k = 0; k < Number(itersArg); k++) f();
  times.push(Number(process.hrtime.bigint() - t0) / Number(itersArg));
}
times.sort((a, b) => a - b);
const ns = times[times.length >> 1];
console.log(`${ns.toFixed(0)} ${(doc.length / ns).toFixed(3)}`);
