// bench/wasm: clever-json's wasm modules (and, when built, yyjson and simdjson through
// emscripten) on one file: ns per call for each op, median of ROUNDS rounds of ITERS calls.
//   node --no-maglev bench/wasm/bench.mjs MODULE.wasm FILE OP [ITERS] [ROUNDS]
//   OP: validate | stage1 | minify | parse | roundtrip
import { readFileSync } from "node:fs";

const [path, file, op, itersArg = "20", roundsArg = "5"] = process.argv.slice(2);
const ex = new WebAssembly.Instance(new WebAssembly.Module(readFileSync(path)), {}).exports;
const mem = ex.memory;
const B = BigInt, N = Number;
const doc = readFileSync(file);
const n = doc.length;
const align = (x) => Math.ceil(x / 64) * 64;
const l = {};
l.doc = align(N(ex.__heap_base.value));
l.idxN = N(ex.clever_json_idx_size(B(n))); l.tapeN = N(ex.clever_json_tape_size(B(n)));
l.strsN = N(ex.clever_json_strs_size(B(n))); l.stackN = N(ex.clever_json_stack_size());
l.outN = Math.max(N(ex.clever_json_write_size(B(n))), N(ex.clever_json_minify_size(B(n))));
l.idx = align(l.doc + n + 64); l.tape = align(l.idx + 4 * l.idxN); l.strs = align(l.tape + 8 * l.tapeN);
l.stack = align(l.strs + l.strsN); l.out = align(l.stack + 8 * l.stackN);
const need = Math.ceil((l.out + l.outN) / 65536) - mem.buffer.byteLength / 65536;
if (need > 0) mem.grow(need);
new Uint8Array(mem.buffer).set(doc, l.doc);
const parse = () => ex.clever_json_parse(l.doc, B(n + 64), B(n), l.idx, B(l.idxN), l.tape, B(l.tapeN), l.strs, B(l.strsN), l.stack, B(l.stackN));
const ops = {
  validate: () => ex.clever_json_validate(l.doc, B(n), l.idx, B(l.idxN), l.stack, B(l.stackN)),
  stage1: () => ex.clever_json_stage1(l.doc, B(n), l.idx, B(l.idxN)),
  minify: () => ex.clever_json_minify(l.doc, B(n), l.out, B(l.outN)),
  parse,
  roundtrip: () => { const t = parse(); return ex.clever_json_write(l.tape, B(l.tapeN), t, l.strs, B(l.strsN), l.out, B(l.outN), l.stack, B(l.stackN)); },
  "JSON.parse": null,
};
let f = ops[op];
const text = doc.toString("utf8");
if (op === "JSON.parse") f = () => JSON.parse(text);
const first = f();
if (op === "validate" && first !== 0n) throw new Error(`validate failed: ${first}`);
if (op !== "JSON.parse" && op !== "validate" && ex.clever_json_is_error(first)) throw new Error("op failed");
for (let k = 0; k < 3; k++) f();
const iters = Number(itersArg), times = [];
for (let r = 0; r < Number(roundsArg); r++) {
  const t0 = process.hrtime.bigint();
  for (let k = 0; k < iters; k++) f();
  times.push(Number(process.hrtime.bigint() - t0) / iters);
}
times.sort((a, b) => a - b);
const ns = times[times.length >> 1];
console.log(`${ns.toFixed(0)} ${(n / ns).toFixed(3)}`);
